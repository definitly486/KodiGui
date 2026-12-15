#include <QApplication>
#ifdef Q_OS_ANDROID
#include <QJniObject>
#include <QCoreApplication>
#endif
#include <QMainWindow>
#include <QWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QSlider>
#include <QSpinBox>
#include <QGroupBox>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QUrl>
#include <QRegularExpression>
#include <QTimer>
#include <QDateTime>
#include <QStringList>
#include <QScrollArea>
#include <QTabWidget>
#include <QByteArray>
#include <QFont>
#include <QFrame>
#include <QTextEdit>
#include <QTextDocument>
#include <QClipboard>
#include <QThread>
#include <QPointer>
#include <QFile>
#include <QDir>
#include <QStandardPaths>
#include <functional>
#include <mutex>
#include <cstring>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <unistd.h>
#include <libssh2.h>



struct SshResult {
    bool ok = false;
    bool needsTrust = false;
    QString fingerprint;
    QString output;
    QString error;
    int exitCode = -1;
};

static SshResult executeSsh(const QString &host, int port, const QString &user,
                            const QString &password, const QString &expectedFingerprint,
                            const QString &command)
{
    SshResult result;
    static std::once_flag initFlag;
    static int initStatus = LIBSSH2_ERROR_INVAL;
    std::call_once(initFlag, [] { initStatus = libssh2_init(0); });
    if (initStatus != 0) {
        result.error = QStringLiteral("Не удалось инициализировать libssh2");
        return result;
    }

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo *addresses = nullptr;
    const QByteArray hostBytes = host.toUtf8();
    const QByteArray portBytes = QByteArray::number(port);
    const int lookup = getaddrinfo(hostBytes.constData(), portBytes.constData(), &hints, &addresses);
    if (lookup != 0) {
        result.error = QStringLiteral("Не удалось разрешить адрес: ") + QString::fromLocal8Bit(gai_strerror(lookup));
        return result;
    }

    int sock = -1;
    for (addrinfo *addr = addresses; addr; addr = addr->ai_next) {
        sock = ::socket(addr->ai_family, addr->ai_socktype, addr->ai_protocol);
        if (sock < 0)
            continue;
        timeval timeout{};
        timeout.tv_sec = 8;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
        if (::connect(sock, addr->ai_addr, addr->ai_addrlen) == 0)
            break;
        ::close(sock);
        sock = -1;
    }
    freeaddrinfo(addresses);
    if (sock < 0) {
        result.error = QStringLiteral("Не удалось подключиться к ") + host + QStringLiteral(":") + QString::number(port);
        return result;
    }

    LIBSSH2_SESSION *session = libssh2_session_init();
    if (!session) {
        ::close(sock);
        result.error = QStringLiteral("Не удалось создать SSH-сессию");
        return result;
    }
    libssh2_session_set_timeout(session, 10000);
    if (libssh2_session_handshake(session, sock) != 0) {
        result.error = QStringLiteral("SSH handshake не выполнен: ") +
                       [&session]() {
                           char *message = nullptr;
                           int messageLength = 0;
                           libssh2_session_last_error(session, &message, &messageLength, 0);
                           return message ? QString::fromUtf8(message, messageLength)
                                          : QStringLiteral("неизвестная ошибка libssh2");
                       }();
        libssh2_session_free(session);
        ::close(sock);
        return result;
    }

    const char *hash = libssh2_hostkey_hash(session, LIBSSH2_HOSTKEY_HASH_SHA256);
    if (!hash) {
        result.error = QStringLiteral("Сервер не предоставил SSH fingerprint");
        libssh2_session_disconnect(session, "disconnect");
        libssh2_session_free(session);
        ::close(sock);
        return result;
    }
    result.fingerprint = QStringLiteral("SHA256:") +
        QString::fromLatin1(QByteArray(hash, 32).toBase64(QByteArray::Base64Encoding |
                                                          QByteArray::OmitTrailingEquals));

    if (expectedFingerprint.isEmpty()) {
        result.needsTrust = true;
        result.ok = true;
        libssh2_session_disconnect(session, "host key checked");
        libssh2_session_free(session);
        ::close(sock);
        return result;
    }
    if (result.fingerprint != expectedFingerprint) {
        result.error = QStringLiteral("SSH fingerprint изменился! Подключение отклонено.");
        libssh2_session_disconnect(session, "host key mismatch");
        libssh2_session_free(session);
        ::close(sock);
        return result;
    }

    const QByteArray userBytes = user.toUtf8();
    const QByteArray passwordBytes = password.toUtf8();
    if (libssh2_userauth_password(session, userBytes.constData(), passwordBytes.constData()) != 0) {
        result.error = QStringLiteral("SSH-аутентификация не пройдена: ") +
                       [&session]() {
                           char *message = nullptr;
                           int messageLength = 0;
                           libssh2_session_last_error(session, &message, &messageLength, 0);
                           return message ? QString::fromUtf8(message, messageLength)
                                          : QStringLiteral("неизвестная ошибка libssh2");
                       }();
        libssh2_session_disconnect(session, "authentication failed");
        libssh2_session_free(session);
        ::close(sock);
        return result;
    }

    const QByteArray commandBytes = command.toUtf8();
    LIBSSH2_CHANNEL *channel = libssh2_channel_open_session(session);
    if (!channel) {
        result.error = QStringLiteral("Не удалось открыть SSH channel");
    } else if (libssh2_channel_exec(channel, commandBytes.constData()) != 0) {
        result.error = QStringLiteral("Не удалось выполнить удалённую команду");
    } else {
        QByteArray output;
        char buffer[4096];
        for (;;) {
            const ssize_t count = libssh2_channel_read(channel, buffer, sizeof(buffer));
            if (count > 0) {
                output.append(buffer, static_cast<int>(count));
                continue;
            }
            if (count == LIBSSH2_ERROR_EAGAIN)
                continue;
            break;
        }
        for (;;) {
            const ssize_t count = libssh2_channel_read_stderr(channel, buffer, sizeof(buffer));
            if (count > 0) {
                output.append(buffer, static_cast<int>(count));
                continue;
            }
            if (count == LIBSSH2_ERROR_EAGAIN)
                continue;
            break;
        }
        libssh2_channel_wait_eof(channel);
        result.exitCode = libssh2_channel_get_exit_status(channel);
        result.output = QString::fromUtf8(output);
        result.ok = true;
    }

    if (channel) {
        libssh2_channel_close(channel);
        libssh2_channel_free(channel);
    }
    libssh2_session_disconnect(session, "normal shutdown");
    libssh2_session_free(session);
    ::close(sock);
    return result;
}

class KodiRemote final : public QMainWindow {
    Q_OBJECT
public:
    KodiRemote() : network_(new QNetworkAccessManager(this)) {
        setWindowTitle(QStringLiteral("KodiGui"));
        resize(480, 820);
        buildUi();
        loadSettings();
        setStyleSheet(QStringLiteral(
            "QMainWindow,QWidget{background:#151922;color:#e8edf5;font-size:15px;}"
            "QGroupBox{border:1px solid #343d4d;border-radius:12px;margin-top:12px;padding:12px;font-weight:600;}"
            "QGroupBox::title{subcontrol-origin:margin;left:12px;padding:0 5px;color:#8fb7ff;}"
            "QPushButton{background:#283449;border:1px solid #3c4b64;border-radius:10px;padding:12px;min-height:24px;}"
            "QPushButton:pressed{background:#42659a;} QPushButton#primary{background:#2866bd;}"
            "QLineEdit,QSpinBox{background:#202938;border:1px solid #3c4b64;border-radius:8px;padding:9px;}"
            "QSlider::groove:horizontal{height:6px;background:#3c4b64;border-radius:3px;}"
            "QSlider::handle:horizontal{background:#75aaff;width:18px;margin:-7px 0;border-radius:9px;}"
        ));
    }

private:
    QNetworkAccessManager *network_;
    QLineEdit *host_{};
    QSpinBox *port_{};
    QLineEdit *user_{};
    QLineEdit *password_{};
    QLabel *status_{};
    QLabel *nowPlaying_{};
    QSlider *volume_{};
    int requestId_ = 1;
    QLineEdit *sshHost_{};
    QSpinBox *sshPort_{};
    QLineEdit *sshUser_{};
    QLineEdit *sshPassword_{};
    QLineEdit *sshCommand_{};
    QTextEdit *sshOutput_{};
    QPushButton *sshTestButton_{};
    QPushButton *sshRunButton_{};
    bool sshBusy_ = false;
    bool urlSshBusy_ = false;
    QLineEdit *kodidlpUrl_{};
    QLineEdit *iptvUrl_{};
    QTextEdit *urlInfo_{};
    QLineEdit *matchTvUrl_{};
    QTextEdit *matchTvInfo_{};
    bool matchTvSshBusy_ = false;

    void buildUi() {
        auto *root = new QWidget;
        auto *layout = new QVBoxLayout(root);
        layout->setContentsMargins(16, 16, 16, 16);
        layout->setSpacing(12);

        auto *header = new QHBoxLayout;
        auto *title = new QLabel(QStringLiteral("KodiGui"));
        QFont titleFont = title->font(); titleFont.setPointSize(24); titleFont.setBold(true); title->setFont(titleFont);
        status_ = new QLabel(QStringLiteral("Не подключено"));
        status_->setStyleSheet(QStringLiteral("color:#ffbd69;font-weight:600;"));
        header->addWidget(title); header->addStretch(); header->addWidget(status_);
        layout->addLayout(header);

        auto *browserButton = new QPushButton(QStringLiteral("Открыть браузер и Okko"));
        browserButton->setObjectName("primary");
        layout->addWidget(browserButton);
        connect(browserButton, &QPushButton::clicked, this, [this] {
#ifdef Q_OS_ANDROID
            QNativeInterface::QAndroidApplication::runOnAndroidMainThread([] {
                const QJniObject context = QNativeInterface::QAndroidApplication::context();
                QJniObject::callStaticMethod<void>(
                    "org/definitly486/kodigui/BrowserActivity",
                    "open",
                    "(Landroid/content/Context;)V",
                    context.object<jobject>());
            });
#else
            QMessageBox::information(this, QStringLiteral("Браузер"),
                QStringLiteral("Браузер доступен в Android-сборке."));
#endif
        });

        auto *connection = new QGroupBox(QStringLiteral("Подключение к Kodi"));
        auto *form = new QFormLayout(connection);
        host_ = new QLineEdit; host_->setText(QStringLiteral("192.168.8.45")); host_->setPlaceholderText(QStringLiteral("192.168.8.45"));
        port_ = new QSpinBox; port_->setRange(1,65535); port_->setValue(8081);
        user_ = new QLineEdit; user_->setPlaceholderText(QStringLiteral("необязательно"));
        password_ = new QLineEdit; password_->setEchoMode(QLineEdit::Password); password_->setPlaceholderText(QStringLiteral("необязательно"));
        form->addRow(QStringLiteral("IP / имя:"), host_);
        form->addRow(QStringLiteral("Порт JSON-RPC:"), port_);
        form->addRow(QStringLiteral("Логин:"), user_);
        form->addRow(QStringLiteral("Пароль:"), password_);
        auto *connectionButtons = new QHBoxLayout;
        auto *save = new QPushButton(QStringLiteral("Сохранить"));
        auto *test = new QPushButton(QStringLiteral("Проверить связь")); test->setObjectName("primary");
        connectionButtons->addWidget(save); connectionButtons->addWidget(test);
        form->addRow(connectionButtons);
        layout->addWidget(connection);
        connect(save,&QPushButton::clicked,this,[this]{saveSettings();setStatus(QStringLiteral("Настройки сохранены"),"#8fb7ff");});
        connect(test,&QPushButton::clicked,this,[this]{call(QStringLiteral("JSONRPC.Ping"),{},[this](const QJsonObject &){setStatus(QStringLiteral("Kodi доступен"),"#62d995");refreshNowPlaying();});});

        auto *remote = new QGroupBox(QStringLiteral("Пульт Kodi"));
        auto *grid = new QGridLayout(remote);
        auto add = [this,grid](const QString &text,const QString &action,int row,int col,int rs=1,int cs=1){
            auto *b = new QPushButton(text); grid->addWidget(b,row,col,rs,cs);
            connect(b,&QPushButton::clicked,this,[this,action]{inputAction(action);});
        };
        add(QStringLiteral("⌂\nДомой"),QStringLiteral("home"),0,1);
        add(QStringLiteral("◀\nНазад"),QStringLiteral("back"),1,0);
        add(QStringLiteral("▲"),QStringLiteral("up"),1,1);
        add(QStringLiteral("⋮\nМеню"),QStringLiteral("contextmenu"),1,2);
        add(QStringLiteral("◀"),QStringLiteral("left"),2,0);
        add(QStringLiteral("OK"),QStringLiteral("select"),2,1);
        add(QStringLiteral("▶"),QStringLiteral("right"),2,2);
        add(QStringLiteral("▼"),QStringLiteral("down"),3,1);
        add(QStringLiteral("⏮"),QStringLiteral("skipprevious"),4,0);
        add(QStringLiteral("⏯\nПауза"),QStringLiteral("playpause"),4,1);
        add(QStringLiteral("⏭"),QStringLiteral("skipnext"),4,2);
        layout->addWidget(remote);

        auto *playback = new QGroupBox(QStringLiteral("Воспроизведение и звук"));
        auto *playLayout = new QVBoxLayout(playback);
        nowPlaying_ = new QLabel(QStringLiteral("Сейчас ничего не воспроизводится")); nowPlaying_->setWordWrap(true);
        playLayout->addWidget(nowPlaying_);
        auto *playButtons = new QHBoxLayout;
        auto *stop = new QPushButton(QStringLiteral("Стоп"));
        auto *refresh = new QPushButton(QStringLiteral("Обновить"));
        playButtons->addWidget(stop); playButtons->addWidget(refresh); playLayout->addLayout(playButtons);
        connect(stop,&QPushButton::clicked,this,[this]{activePlayerAction(QStringLiteral("Player.Stop"));});
        connect(refresh,&QPushButton::clicked,this,&KodiRemote::refreshNowPlaying);
        auto *volumeRow = new QHBoxLayout;
        volumeRow->addWidget(new QLabel(QStringLiteral("Громкость")));
        volume_ = new QSlider(Qt::Horizontal); volume_->setRange(0,100); volume_->setValue(50);
        auto *volumeValue = new QLabel(QStringLiteral("50%"));
        volumeRow->addWidget(volume_); volumeRow->addWidget(volumeValue); playLayout->addLayout(volumeRow);
        connect(volume_,&QSlider::valueChanged,this,[this,volumeValue](int value){volumeValue->setText(QString::number(value)+"%");});
        connect(volume_,&QSlider::sliderReleased,this,[this]{call(QStringLiteral("Application.SetVolume"),{{"volume",volume_->value()}});});
        layout->addWidget(playback);

        auto *power = new QGroupBox(QStringLiteral("Питание"));
        auto *powerLayout = new QHBoxLayout(power);
        auto *shutdown = new QPushButton(QStringLiteral("Выключить Kodi"));
        shutdown->setStyleSheet(QStringLiteral("QPushButton{background:#713d45;border-color:#98515b;}"));
        powerLayout->addWidget(shutdown); layout->addWidget(power);
        connect(shutdown,&QPushButton::clicked,this,[this]{
            if(QMessageBox::question(this,QStringLiteral("Выключить Kodi?"),QStringLiteral("Завершить работу Kodi?"))==QMessageBox::Yes)
                call(QStringLiteral("System.Shutdown"));
        });

        auto *sshBox = new QGroupBox(QStringLiteral("SSH-управление удалённым устройством"));
        auto *sshLayout = new QVBoxLayout(sshBox);
        auto *sshForm = new QFormLayout;
        sshHost_ = new QLineEdit(QStringLiteral("192.168.8.45"));
        sshPort_ = new QSpinBox; sshPort_->setRange(1, 65535); sshPort_->setValue(22);
        sshUser_ = new QLineEdit(QStringLiteral("pi"));
        sshPassword_ = new QLineEdit; sshPassword_->setEchoMode(QLineEdit::Password);
        sshPassword_->setPlaceholderText(QStringLiteral("Пароль SSH"));
        sshForm->addRow(QStringLiteral("Адрес:"), sshHost_);
        sshForm->addRow(QStringLiteral("Порт:"), sshPort_);
        sshForm->addRow(QStringLiteral("Пользователь:"), sshUser_);
        sshForm->addRow(QStringLiteral("Пароль:"), sshPassword_);
        sshLayout->addLayout(sshForm);
        sshCommand_ = new QLineEdit(QStringLiteral("uname -a"));
        sshCommand_->setPlaceholderText(QStringLiteral("Команда на удалённом устройстве"));
        sshLayout->addWidget(sshCommand_);
        auto *sshButtons = new QHBoxLayout;
        sshTestButton_ = new QPushButton(QStringLiteral("Проверить SSH"));
        sshRunButton_ = new QPushButton(QStringLiteral("Выполнить команду"));
        sshRunButton_->setObjectName("primary");
        sshButtons->addWidget(sshTestButton_);
        sshButtons->addWidget(sshRunButton_);
        sshLayout->addLayout(sshButtons);
        sshOutput_ = new QTextEdit;
        sshOutput_->setReadOnly(true);
        sshOutput_->setPlaceholderText(QStringLiteral("Здесь появится ответ удалённой системы"));
        sshOutput_->setMinimumHeight(110);
        sshLayout->addWidget(sshOutput_);
        auto *sshNote = new QLabel(QStringLiteral(
            "Пароль не сохраняется. При первом подключении приложение покажет fingerprint сервера; "
            "сверьте его с администратором и подтвердите доверие."));
        sshNote->setWordWrap(true);
        sshNote->setStyleSheet(QStringLiteral("color:#9aa8bb;font-size:12px;"));
        sshLayout->addWidget(sshNote);
        layout->addWidget(sshBox);
        connect(sshTestButton_, &QPushButton::clicked, this, [this]{ runSshCommand(true); });
        connect(sshRunButton_, &QPushButton::clicked, this, [this]{ runSshCommand(false); });

        layout->addStretch();
        auto *foot = new QLabel(QStringLiteral("Android Lite • управление через Kodi JSON-RPC"));
        foot->setStyleSheet(QStringLiteral("color:#7f8da3;font-size:12px;")); layout->addWidget(foot);
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(root);
        auto *tabs = new QTabWidget;
        tabs->addTab(scroll, QStringLiteral("Пульт"));

        // URL tab mirrors the desktop KodiGui URL page: kodidlp + echoplaylist.
        auto *urlPage = new QWidget;
        auto *urlLayout = new QVBoxLayout(urlPage);
        urlLayout->setContentsMargins(16, 16, 16, 16);
        urlLayout->setSpacing(12);
        auto *urlForm = new QFormLayout;
        kodidlpUrl_ = new QLineEdit;
        kodidlpUrl_->setPlaceholderText(QStringLiteral("Введите URL для KodiDL"));
        iptvUrl_ = new QLineEdit;
        iptvUrl_->setPlaceholderText(QStringLiteral("Введите URL плейлиста / IPTV"));
        urlForm->addRow(QStringLiteral("kodidlp:"), kodidlpUrl_);
        urlForm->addRow(QStringLiteral("echoplaylist:"), iptvUrl_);
        urlLayout->addLayout(urlForm);

        auto *kodidlpButtons = new QHBoxLayout;
        auto *runKodidlpButton = new QPushButton(QStringLiteral("run"));
        runKodidlpButton->setObjectName("primary");
        auto *urlInfoButton = new QPushButton(QStringLiteral("info"));
        auto *clearUrls = new QPushButton(QStringLiteral("clear url"));
        kodidlpButtons->addWidget(runKodidlpButton);
        kodidlpButtons->addWidget(urlInfoButton);
        kodidlpButtons->addWidget(clearUrls);
        urlLayout->addLayout(kodidlpButtons);

        auto *iptvButtons = new QHBoxLayout;
        auto *runIptv = new QPushButton(QStringLiteral("run"));
        runIptv->setObjectName("primary");
        iptvButtons->addWidget(runIptv);
        iptvButtons->addStretch();
        urlLayout->addLayout(iptvButtons);

        urlInfo_ = new QTextEdit;
        urlInfo_->setReadOnly(true);
        urlInfo_->setMinimumHeight(120);
        urlInfo_->setPlaceholderText(QStringLiteral("Здесь появится информация о URL и результате запуска"));
        urlLayout->addWidget(urlInfo_, 1);

        connect(runKodidlpButton, &QPushButton::clicked, this, [this] { runKodidlp(); });
        connect(runIptv, &QPushButton::clicked, this, [this] { runEchoPlaylist(); });
        connect(urlInfoButton, &QPushButton::clicked, this, [this] { showStreamlinkInfo(); });
        connect(clearUrls, &QPushButton::clicked, this, [this] {
            kodidlpUrl_->clear();
            iptvUrl_->clear();
            urlInfo_->clear();
        });

        tabs->addTab(urlPage, QStringLiteral("URL"));

        // Match TV tab: URL capture, IPTV Simple Client, Streamlink and on-air schedule.
        auto *matchTvPage = new QWidget;
        auto *matchTvLayout = new QVBoxLayout(matchTvPage);
        matchTvLayout->setContentsMargins(16, 16, 16, 16);
        matchTvLayout->setSpacing(10);
        auto *matchTvIntro = new QLabel(QStringLiteral(
            "Матч ТВ • откройте эфир в браузере, скопируйте найденный media URL и вставьте его сюда."));
        matchTvIntro->setWordWrap(true);
        matchTvIntro->setStyleSheet(QStringLiteral("color:#aab8ca;font-size:12px;"));
        matchTvLayout->addWidget(matchTvIntro);
        matchTvUrl_ = new QLineEdit;
        matchTvUrl_->setPlaceholderText(QStringLiteral("URL потока MatchTV (.m3u8 / .mpd / HTTP)"));
        matchTvLayout->addWidget(matchTvUrl_);
        auto *matchTvBrowserButtons = new QHBoxLayout;
        auto *openMatchTvBrowser = new QPushButton(QStringLiteral("Открыть Match ТВ"));
        openMatchTvBrowser->setObjectName("primary");
        auto *pasteMatchTvUrl = new QPushButton(QStringLiteral("Вставить URL"));
        auto *clearMatchTvUrl = new QPushButton(QStringLiteral("Очистить"));
        matchTvBrowserButtons->addWidget(openMatchTvBrowser);
        matchTvBrowserButtons->addWidget(pasteMatchTvUrl);
        matchTvBrowserButtons->addWidget(clearMatchTvUrl);
        matchTvLayout->addLayout(matchTvBrowserButtons);

        auto *matchTvIptv = new QGroupBox(QStringLiteral("IPTV Simple Client"));
        auto *matchTvIptvLayout = new QVBoxLayout(matchTvIptv);
        auto *playMatchTvIptvButton = new QPushButton(QStringLiteral("Запустить поток через IPTV"));
        playMatchTvIptvButton->setObjectName("primary");
        matchTvIptvLayout->addWidget(playMatchTvIptvButton);
        matchTvLayout->addWidget(matchTvIptv);

        auto *matchTvStreamlink = new QGroupBox(QStringLiteral("Streamlink → match.mp4"));
        auto *matchTvStreamlinkLayout = new QGridLayout(matchTvStreamlink);
        auto *startMatchTvStreamlinkButton = new QPushButton(QStringLiteral("Скачать / записать"));
        startMatchTvStreamlinkButton->setObjectName("primary");
        auto *stopMatchTvStreamlinkButton = new QPushButton(QStringLiteral("Остановить Streamlink"));
        auto *playMatchTvFileButton = new QPushButton(QStringLiteral("Открыть match.mp4 в Kodi"));
        matchTvStreamlinkLayout->addWidget(startMatchTvStreamlinkButton, 0, 0);
        matchTvStreamlinkLayout->addWidget(stopMatchTvStreamlinkButton, 0, 1);
        matchTvStreamlinkLayout->addWidget(playMatchTvFileButton, 1, 0, 1, 2);
        matchTvLayout->addWidget(matchTvStreamlink);

        auto *matchTvSchedule = new QGroupBox(QStringLiteral("Матч сейчас"));
        auto *matchTvScheduleLayout = new QVBoxLayout(matchTvSchedule);
        auto *refreshMatchTvScheduleButton = new QPushButton(QStringLiteral("Получить текущую и ближайшие программы"));
        matchTvScheduleLayout->addWidget(refreshMatchTvScheduleButton);
        matchTvLayout->addWidget(matchTvSchedule);

        matchTvInfo_ = new QTextEdit;
        matchTvInfo_->setReadOnly(true);
        matchTvInfo_->setMinimumHeight(130);
        matchTvInfo_->setPlaceholderText(QStringLiteral("Здесь появится ход выполнения и программа эфира"));
        matchTvLayout->addWidget(matchTvInfo_, 1);

        connect(openMatchTvBrowser, &QPushButton::clicked, this, [this] { openMatchTvInBrowser(); });
        connect(pasteMatchTvUrl, &QPushButton::clicked, this, [this] {
            const QString clipboard = QApplication::clipboard()->text().trimmed();
            if (clipboard.isEmpty())
                matchTvInfo_->append(QStringLiteral("[Буфер обмена пуст]"));
            else {
                matchTvUrl_->setText(clipboard);
                matchTvInfo_->append(QStringLiteral("[URL вставлен из буфера обмена]"));
            }
        });
        connect(clearMatchTvUrl, &QPushButton::clicked, this, [this] {
            matchTvUrl_->clear();
            matchTvInfo_->clear();
        });
        connect(playMatchTvIptvButton, &QPushButton::clicked, this, [this] { playMatchTvIptv(); });
        connect(startMatchTvStreamlinkButton, &QPushButton::clicked, this, [this] { startMatchTvStreamlink(); });
        connect(stopMatchTvStreamlinkButton, &QPushButton::clicked, this, [this] { stopMatchTvStreamlink(); });
        connect(playMatchTvFileButton, &QPushButton::clicked, this, [this] { playMatchTvFile(); });
        connect(refreshMatchTvScheduleButton, &QPushButton::clicked, this, [this] { refreshMatchTvSchedule(); });
        tabs->addTab(matchTvPage, QStringLiteral("Матч ТВ"));
        setCentralWidget(tabs);
    }


    static QString shellQuote(QString value) {
        value.replace(QStringLiteral("'"), QStringLiteral("'\\''"));
        return QStringLiteral("'") + value + QStringLiteral("'");
    }

    QString normalizedKodidlpUrl() const {
        const QString input = kodidlpUrl_->text().trimmed();
        static const QRegularExpression vksportRe(
            QStringLiteral("^https://vksport\\.vkvideo\\.ru/(?:live|video)-(\\d+_\\d+)(?:\\?.*)?$"));
        const auto match = vksportRe.match(input);
        return match.hasMatch()
            ? QStringLiteral("https://vk.ru/video-") + match.captured(1)
            : input;
    }

    void runUrlSsh(const QString &command, std::function<void(const SshResult &)> done) {
        if (urlSshBusy_) {
            urlInfo_->append(QStringLiteral("[Дождитесь завершения предыдущей SSH-команды]"));
            return;
        }
        const QString host = sshHost_->text().trimmed();
        const QString user = sshUser_->text().trimmed();
        const QString password = sshPassword_->text();
        const int port = sshPort_->value();
        if (host.isEmpty() || user.isEmpty() || password.isEmpty()) {
            urlInfo_->append(QStringLiteral("[Для URL-функций заполните адрес, пользователя и пароль в разделе SSH]"));
            return;
        }

        QSettings settings(QStringLiteral("definitly486"), QStringLiteral("KodiGuiAndroid"));
        settings.setValue(QStringLiteral("ssh/host"), host);
        settings.setValue(QStringLiteral("ssh/port"), port);
        settings.setValue(QStringLiteral("ssh/user"), user);
        settings.sync();
        const QString fingerprintKey = sshFingerprintKey();
        const QString expectedFingerprint = settings.value(fingerprintKey).toString();
        urlSshBusy_ = true;
        urlInfo_->append(QStringLiteral("[SSH: ") + host + QStringLiteral("]"));

        QPointer<KodiRemote> safeThis(this);
        QThread *worker = QThread::create([safeThis, host, user, password, port, command,
                                           expectedFingerprint, fingerprintKey, done] {
            const SshResult result = executeSsh(host, port, user, password,
                                                expectedFingerprint, command);
            if (!safeThis)
                return;
            QMetaObject::invokeMethod(safeThis, [safeThis, result, command, fingerprintKey, done] {
                if (!safeThis)
                    return;
                safeThis->urlSshBusy_ = false;
                if (result.needsTrust) {
                    const QString prompt = QStringLiteral(
                        "Новый SSH host key:\n\n%1\n\nСверьте fingerprint с сервером и подтвердите доверие.")
                        .arg(result.fingerprint);
                    if (QMessageBox::question(safeThis, QStringLiteral("Проверка SSH host key"), prompt)
                        == QMessageBox::Yes) {
                        QSettings settings(QStringLiteral("definitly486"), QStringLiteral("KodiGuiAndroid"));
                        settings.setValue(fingerprintKey, result.fingerprint);
                        settings.sync();
                        safeThis->runUrlSsh(command, done);
                    } else {
                        safeThis->urlInfo_->append(QStringLiteral("[SSH-подключение отменено: host key не принят]"));
                    }
                    return;
                }
                done(result);
            }, Qt::QueuedConnection);
        });
        connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        worker->start();
    }

    QString streamlinkCommand(const QStringList &arguments) const {
        QStringList quoted;
        for (const QString &argument : arguments)
            quoted.append(shellQuote(argument));
        return QStringLiteral("SL=\"$(command -v streamlink 2>/dev/null || printf '%s' \"$HOME/.local/bin/streamlink\")\"; "
                              "test -x \"$SL\" || { echo 'Streamlink не найден на Kodi-сервере'; exit 127; }; "
                              "\"$SL\" ") + quoted.join(QLatin1Char(' '));
    }

    void showStreamlinkInfo() {
        const QString input = normalizedKodidlpUrl();
        if (input.isEmpty()) {
            urlInfo_->setPlainText(QStringLiteral("[Введите URL для Streamlink]"));
            return;
        }
        urlInfo_->setPlainText(QStringLiteral("[Получение информации Streamlink...]\n") + input);
        runUrlSsh(streamlinkCommand({input}), [this](const SshResult &result) {
            if (!result.ok || result.exitCode != 0) {
                urlInfo_->append(QStringLiteral("[Ошибка Streamlink: %1]\n%2")
                                     .arg(result.error, result.output));
                return;
            }
            urlInfo_->append(result.output.trimmed());
        });
    }

    void runKodidlp() {
        const QString input = normalizedKodidlpUrl();
        if (input.isEmpty()) {
            urlInfo_->append(QStringLiteral("[Введите URL для kodidlp]"));
            return;
        }
        const QUrl parsed(input);
        if (!parsed.isValid() || parsed.host().isEmpty() ||
            (parsed.scheme() != QStringLiteral("http") &&
             parsed.scheme() != QStringLiteral("https"))) {
            urlInfo_->append(QStringLiteral("[Некорректный URL: ") + input + QStringLiteral("]"));
            return;
        }

        urlInfo_->clear();
        urlInfo_->append(QStringLiteral("[Проверка IPTV Simple Client...]"));
        call(QStringLiteral("Addons.GetAddonDetails"),
             {{"addonid", QStringLiteral("pvr.iptvsimple")},
              {"properties", QJsonArray{QStringLiteral("name"), QStringLiteral("enabled"), QStringLiteral("version")}}},
             [this, input](const QJsonObject &response) {
            const QJsonObject addon = response.value(QStringLiteral("result")).toObject()
                                          .value(QStringLiteral("addon")).toObject();
            if (addon.isEmpty() || !addon.value(QStringLiteral("enabled")).toBool(false)) {
                urlInfo_->append(QStringLiteral("[IPTV Simple Client не установлен или выключен. Запуск отменён.]"));
                return;
            }
            urlInfo_->append(QStringLiteral("[IPTV Simple Client включён]"));
            urlInfo_->append(QStringLiteral("[Получение доступных качеств Streamlink...]"));
            runUrlSsh(streamlinkCommand({input}), [this, input](const SshResult &probe) {
                if (!probe.ok || probe.exitCode != 0) {
                    urlInfo_->append(QStringLiteral("[Streamlink завершился с ошибкой]\n") + probe.output + probe.error);
                    return;
                }
                static const QRegularExpression streamsRe(
                    QStringLiteral("Available streams:\\s*([^\\r\\n]+)"));
                const auto match = streamsRe.match(probe.output);
                QString quality = QStringLiteral("best");
                if (match.hasMatch()) {
                    const QStringList streams = match.captured(1).split(QLatin1Char(','), Qt::SkipEmptyParts);
                    if (streams.size() >= 3)
                        quality = streams.at(2).trimmed();
                    else if (!streams.isEmpty())
                        quality = streams.last().trimmed();
                }
                urlInfo_->append(QStringLiteral("[Выбрано качество: %1]").arg(quality));
                QString resolveCommand = streamlinkCommand(
                    {QStringLiteral("--stream-url"), input, quality});
                resolveCommand += QStringLiteral(" 2>/dev/null");
                runUrlSsh(resolveCommand, [this](const SshResult &resolved) {
                    const QString streamUrl = resolved.output.trimmed();
                    if (!resolved.ok || resolved.exitCode != 0 ||
                        !(streamUrl.startsWith(QStringLiteral("http://")) ||
                          streamUrl.startsWith(QStringLiteral("https://")))) {
                        urlInfo_->append(QStringLiteral("[Streamlink не смог получить прямой URL потока]\n")
                                         + resolved.output + resolved.error);
                        return;
                    }
                    urlInfo_->append(QStringLiteral("[Поток получен. Остановка плеера Kodi...]"));
                    call(QStringLiteral("Player.Stop"), {{"playerid", 1}},
                         [this, streamUrl](const QJsonObject &) {
                        QTimer::singleShot(3000, this, [this, streamUrl] {
                            const QString playlistLine = streamUrl +
                                QStringLiteral("|user-agent=Mozilla/5.0 (X11; FreeBSD amd64; rv:77.0) "
                                               "Gecko/20100101 Firefox/77.0\n");
                            const QString command =
                                QStringLiteral("mkdir -p \"$HOME/kodigui\" && printf '%s' %1 > /var/www/html/list.m3u")
                                    .arg(shellQuote(playlistLine));
                            urlInfo_->append(QStringLiteral("[Загрузка временного IPTV-плейлиста...]"));
                            runUrlSsh(command, [this](const SshResult &uploaded) {
                                if (!uploaded.ok || uploaded.exitCode != 0) {
                                    urlInfo_->append(QStringLiteral("[Ошибка записи /var/www/html/list.m3u]\n")
                                                     + uploaded.output + uploaded.error);
                                    return;
                                }
                                call(QStringLiteral("Addons.SetAddonEnabled"),
                                     {{"addonid", QStringLiteral("pvr.iptvsimple")}, {"enabled", false}},
                                     [this](const QJsonObject &) {
                                    call(QStringLiteral("Addons.SetAddonEnabled"),
                                         {{"addonid", QStringLiteral("pvr.iptvsimple")}, {"enabled", true}},
                                         [this](const QJsonObject &) {
                                        urlInfo_->append(QStringLiteral("[IPTV Simple Client перезапущен; ожидание обновления плейлиста...]"));
                                        QTimer::singleShot(3000, this, [this] {
                                            call(QStringLiteral("Player.Open"),
                                                 {{"item", QJsonObject{{"channelid", 1}}}},
                                                 [this](const QJsonObject &) {
                                                urlInfo_->append(QStringLiteral("[KODIDLP завершён: плейлист загружен, канал 1 открыт]"));
                                            });
                                        });
                                    });
                                });
                            });
                        });
                    });
                });
            });
        });
    }

    void runEchoPlaylist() {
        const QString input = iptvUrl_->text().trimmed();
        if (input.isEmpty()) {
            urlInfo_->setPlainText(QStringLiteral("[Введите URL для echoplaylist]"));
            return;
        }
        const QUrl parsed(input);
        if (!parsed.isValid() || parsed.host().isEmpty() ||
            (parsed.scheme() != QStringLiteral("http") &&
             parsed.scheme() != QStringLiteral("https") &&
             parsed.scheme() != QStringLiteral("rtsp") &&
             parsed.scheme() != QStringLiteral("udp") &&
             parsed.scheme() != QStringLiteral("rtmp"))) {
            urlInfo_->append(QStringLiteral("[Некорректный URL: ") + input + QStringLiteral("]"));
            return;
        }
        const QString playlist = QStringLiteral("#EXTM3U\n#EXTINF:-1,My Channel Name\n") + input + QLatin1Char('\n');
        const QString command = QStringLiteral("printf '%s' %1 > /var/www/html/list.m3u")
                                    .arg(shellQuote(playlist));
        urlInfo_->setPlainText(QStringLiteral("[Остановка плеера Kodi...]"));
        call(QStringLiteral("Player.Stop"), {{"playerid", 1}}, [this, command](const QJsonObject &) {
            urlInfo_->append(QStringLiteral("[Запись list.m3u на Kodi-сервер...]"));
            runUrlSsh(command, [this](const SshResult &uploaded) {
                if (!uploaded.ok || uploaded.exitCode != 0) {
                    urlInfo_->append(QStringLiteral("[Не удалось записать плейлист]\n") +
                                     uploaded.output + uploaded.error);
                    return;
                }
                call(QStringLiteral("Addons.SetAddonEnabled"),
                     {{"addonid", QStringLiteral("pvr.iptvsimple")}, {"enabled", true}},
                     [this](const QJsonObject &) {
                    call(QStringLiteral("PVR.Scan"), {}, [this](const QJsonObject &) {
                        auto poll = std::make_shared<std::function<void(int)>>();
                        *poll = [this, poll](int remaining) {
                            call(QStringLiteral("PVR.GetChannelGroups"), {},
                                 [this, poll, remaining](const QJsonObject &groupsResponse) {
                                const QJsonArray groups = groupsResponse.value(QStringLiteral("result")).toObject()
                                                              .value(QStringLiteral("channelgroups")).toArray();
                                if (groups.isEmpty()) {
                                    if (remaining > 1)
                                        QTimer::singleShot(1000, this, [poll, remaining] { (*poll)(remaining - 1); });
                                    else {
                                        urlInfo_->append(QStringLiteral("[Каналы не появились; пробую открыть channelid=1]"));
                                        call(QStringLiteral("Player.Open"),
                                             {{"item", QJsonObject{{"channelid", 1}}}});
                                    }
                                    return;
                                }
                                const QString groupId = groups.first().toObject()
                                                            .value(QStringLiteral("channelgroupid")).toString();
                                call(QStringLiteral("PVR.GetChannels"),
                                     {{"channelgroupid", groupId},
                                      {"properties", QJsonArray{QStringLiteral("channelnumber"), QStringLiteral("label")}}},
                                     [this](const QJsonObject &channelsResponse) {
                                    const QJsonArray channels = channelsResponse.value(QStringLiteral("result")).toObject()
                                                                    .value(QStringLiteral("channels")).toArray();
                                    const int channelId = channels.isEmpty()
                                        ? 1 : channels.first().toObject().value(QStringLiteral("channelid")).toInt(1);
                                    call(QStringLiteral("Player.Open"),
                                         {{"item", QJsonObject{{"channelid", channelId}}}},
                                         [this](const QJsonObject &) {
                                        urlInfo_->append(QStringLiteral("[ECHOPLAYLIST: PVR-канал открыт]"));
                                    });
                                });
                            });
                        };
                        (*poll)(3);
                    });
                });
            });
        });
    }



    void openMatchTvInBrowser() {
#ifdef Q_OS_ANDROID
        QNativeInterface::QAndroidApplication::runOnAndroidMainThread([] {
            const QJniObject context = QNativeInterface::QAndroidApplication::context();
            QJniObject::callStaticMethod<void>(
                "org/definitly486/kodigui/BrowserActivity",
                "openMatchTv",
                "(Landroid/content/Context;)V",
                context.object<jobject>());
        });
#else
        matchTvInfo_->append(QStringLiteral("[Открытие Match ТВ доступно в Android-сборке]"));
#endif
        matchTvInfo_->append(QStringLiteral("[В браузере нажмите «URL потока», затем вернитесь сюда и нажмите «Вставить URL»]"));
    }

    bool validMatchTvUrl(QString *value) {
        const QString input = value ? value->trimmed() : QString();
        const QUrl parsed(input);
        if (!parsed.isValid() || parsed.host().isEmpty() ||
            (parsed.scheme() != QStringLiteral("http") &&
             parsed.scheme() != QStringLiteral("https"))) {
            matchTvInfo_->append(QStringLiteral("[Некорректный HTTP(S) URL потока]"));
            return false;
        }
        if (value) *value = input;
        return true;
    }

    void runMatchTvSsh(const QString &command, std::function<void(const SshResult &)> done) {
        if (matchTvSshBusy_) {
            matchTvInfo_->append(QStringLiteral("[Дождитесь завершения предыдущей команды Match ТВ]"));
            return;
        }
        const QString host = sshHost_->text().trimmed();
        const QString user = sshUser_->text().trimmed();
        const QString password = sshPassword_->text();
        const int port = sshPort_->value();
        if (host.isEmpty() || user.isEmpty() || password.isEmpty()) {
            matchTvInfo_->append(QStringLiteral("[Заполните адрес, пользователя и пароль в разделе SSH]"));
            return;
        }
        QSettings settings(QStringLiteral("definitly486"), QStringLiteral("KodiGuiAndroid"));
        settings.setValue(QStringLiteral("ssh/host"), host);
        settings.setValue(QStringLiteral("ssh/port"), port);
        settings.setValue(QStringLiteral("ssh/user"), user);
        settings.sync();
        const QString fingerprintKey = sshFingerprintKey();
        const QString expectedFingerprint = settings.value(fingerprintKey).toString();
        matchTvSshBusy_ = true;
        matchTvInfo_->append(QStringLiteral("[SSH: ") + host + QStringLiteral("]"));
        QPointer<KodiRemote> safeThis(this);
        QThread *worker = QThread::create([safeThis, host, user, password, port, command,
                                           expectedFingerprint, fingerprintKey, done] {
            const SshResult result = executeSsh(host, port, user, password,
                                                expectedFingerprint, command);
            if (!safeThis) return;
            QMetaObject::invokeMethod(safeThis, [safeThis, result, command, fingerprintKey, done] {
                if (!safeThis) return;
                safeThis->matchTvSshBusy_ = false;
                if (result.needsTrust) {
                    const QString prompt = QStringLiteral(
                        "Новый SSH host key:\n\n%1\n\nСверьте fingerprint с сервером и подтвердите доверие.")
                        .arg(result.fingerprint);
                    if (QMessageBox::question(safeThis, QStringLiteral("Проверка SSH host key"), prompt)
                        == QMessageBox::Yes) {
                        QSettings settings(QStringLiteral("definitly486"), QStringLiteral("KodiGuiAndroid"));
                        settings.setValue(fingerprintKey, result.fingerprint);
                        settings.sync();
                        safeThis->runMatchTvSsh(command, done);
                    } else {
                        safeThis->matchTvInfo_->append(QStringLiteral("[SSH-подключение отменено: host key не принят]"));
                    }
                    return;
                }
                if (!result.ok || result.exitCode != 0) {
                    safeThis->matchTvInfo_->append(QStringLiteral("[SSH ошибка: %1]\n%2")
                        .arg(result.error, result.output));
                    return;
                }
                if (!result.output.trimmed().isEmpty())
                    safeThis->matchTvInfo_->append(result.output.trimmed());
                if (done) done(result);
            }, Qt::QueuedConnection);
        });
        connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        worker->start();
    }

    void playMatchTvIptv() {
        QString input = matchTvUrl_->text();
        if (!validMatchTvUrl(&input)) return;
        const QString playlist = QStringLiteral("#EXTM3U\n#EXTINF:-1,Match TV\n") + input + QLatin1Char('\n');
        const QString command = QStringLiteral("mkdir -p /var/www/html && printf '%s' %1 > /var/www/html/list.m3u")
                                    .arg(shellQuote(playlist));
        matchTvInfo_->clear();
        matchTvInfo_->append(QStringLiteral("[Остановка плеера Kodi...]"));
        call(QStringLiteral("Player.Stop"), {{"playerid", 1}}, [this, command](const QJsonObject &) {
            QTimer::singleShot(1000, this, [this, command] {
                matchTvInfo_->append(QStringLiteral("[Запись /var/www/html/list.m3u...]"));
                runMatchTvSsh(command, [this](const SshResult &) {
                    matchTvInfo_->append(QStringLiteral("[Отключение IPTV Simple Client...]"));
                    call(QStringLiteral("Addons.SetAddonEnabled"),
                         {{"addonid", QStringLiteral("pvr.iptvsimple")}, {"enabled", false}},
                         [this](const QJsonObject &) {
                        QTimer::singleShot(4000, this, [this] {
                            matchTvInfo_->append(QStringLiteral("[Повторное включение IPTV Simple Client...]"));
                            call(QStringLiteral("Addons.SetAddonEnabled"),
                                 {{"addonid", QStringLiteral("pvr.iptvsimple")}, {"enabled", true}},
                                 [this](const QJsonObject &) {
                                matchTvInfo_->append(QStringLiteral("[Ожидание готовности PVR...]"));
                                auto waitPvr = std::make_shared<std::function<void(int)>>();
                                *waitPvr = [this, waitPvr](int attempts) {
                                    call(QStringLiteral("PVR.GetProperties"),
                                         {{"properties", QJsonArray{QStringLiteral("available")}}},
                                         [this, waitPvr, attempts](const QJsonObject &response) {
                                        const bool available = response.value(QStringLiteral("result")).toObject()
                                            .value(QStringLiteral("available")).toBool(false);
                                        if (available) {
                                            QTimer::singleShot(1500, this, [this] { pollMatchTvChannels(10); });
                                        } else if (attempts > 1) {
                                            QTimer::singleShot(1000, this, [waitPvr, attempts] { (*waitPvr)(attempts - 1); });
                                        } else {
                                            matchTvInfo_->append(QStringLiteral("[PVR не стал доступен за 20 секунд]"));
                                        }
                                    });
                                };
                                QTimer::singleShot(3000, this, [waitPvr] { (*waitPvr)(20); });
                            });
                        });
                    });
                });
            });
        });
    }

    void pollMatchTvChannels(int attempts) {
        call(QStringLiteral("PVR.GetChannelGroups"),
             {{"channeltype", QStringLiteral("tv")}},
             [this, attempts](const QJsonObject &response) {
            const QJsonArray groups = response.value(QStringLiteral("result")).toObject()
                .value(QStringLiteral("channelgroups")).toArray();
            if (groups.isEmpty()) {
                if (attempts > 1)
                    QTimer::singleShot(1500, this, [this, attempts] { pollMatchTvChannels(attempts - 1); });
                else
                    matchTvInfo_->append(QStringLiteral("[Список групп PVR пуст — каналы не появились]"));
                return;
            }
            const QJsonValue groupId = groups.first().toObject().value(QStringLiteral("channelgroupid"));
            call(QStringLiteral("PVR.GetChannels"),
                 {{"channelgroupid", groupId},
                  {"properties", QJsonArray{QStringLiteral("channel")}}},
                 [this, attempts](const QJsonObject &channelsResponse) {
                const QJsonArray channels = channelsResponse.value(QStringLiteral("result")).toObject()
                    .value(QStringLiteral("channels")).toArray();
                if (channels.isEmpty()) {
                    if (attempts > 1)
                        QTimer::singleShot(1500, this, [this, attempts] { pollMatchTvChannels(attempts - 1); });
                    else
                        matchTvInfo_->append(QStringLiteral("[Список каналов PVR пуст]"));
                    return;
                }
                const QJsonObject first = channels.first().toObject();
                const int channelId = first.value(QStringLiteral("channelid")).toInt();
                matchTvInfo_->append(QStringLiteral("[Открываю канал: %1]").arg(first.value(QStringLiteral("channel")).toString()));
                call(QStringLiteral("Player.Open"),
                     {{"item", QJsonObject{{"channelid", channelId}}}},
                     [this](const QJsonObject &) {
                    matchTvInfo_->append(QStringLiteral("[Матч ТВ запущен через IPTV Simple Client]"));
                });
            });
        });
    }

    void startMatchTvStreamlink() {
        QString input = matchTvUrl_->text();
        if (!validMatchTvUrl(&input)) return;
        const QString quotedUrl = shellQuote(input);
        const QString command =
            "mkdir -p \"$HOME/kodigui\"; "
            "rm -f \"$HOME/kodigui/match.mp4\"; "
            "if [ -s \"$HOME/kodigui/matchtv-streamlink.pid\" ]; then "
            "old_pid=$(cat \"$HOME/kodigui/matchtv-streamlink.pid\"); kill \"$old_pid\" 2>/dev/null || true; fi; "
            "pkill -x streamlink 2>/dev/null || true; sleep 1; "
            "SL=\"$(command -v streamlink 2>/dev/null || printf '%s' \"$HOME/.local/bin/streamlink\")\"; "
            "test -x \"$SL\" || { echo 'Streamlink не найден на Kodi-сервере'; exit 127; }; "
            "nohup \"$SL\" " + quotedUrl +
            " worst -f -o \"$HOME/kodigui/match.mp4\" "
            "> \"$HOME/kodigui/matchtv-streamlink.log\" 2>&1 < /dev/null & "
            "echo $! > \"$HOME/kodigui/matchtv-streamlink.pid\"";
        matchTvInfo_->append(QStringLiteral("[Запуск Streamlink на Kodi-сервере...]"));
        runMatchTvSsh(command, [this](const SshResult &) {
            matchTvInfo_->append(QStringLiteral("[Streamlink запущен. Открываю match.mp4 в Kodi...]"));
            QTimer::singleShot(3000, this, [this] { playMatchTvFile(); });
        });
    }

    void stopMatchTvStreamlink() {
        const QString command =
            "if [ -s \"$HOME/kodigui/matchtv-streamlink.pid\" ]; then "
            "p=$(cat \"$HOME/kodigui/matchtv-streamlink.pid\"); kill \"$p\" 2>/dev/null || true; fi; "
            "pkill -x streamlink 2>/dev/null || true; "
            "rm -f \"$HOME/kodigui/matchtv-streamlink.pid\"";
        runMatchTvSsh(command, [this](const SshResult &) {
            matchTvInfo_->append(QStringLiteral("[Streamlink остановлен]"));
        });
    }

    void playMatchTvFile() {
        matchTvInfo_->append(QStringLiteral("[Открываю kodigui/match.mp4 в Kodi...]"));
        call(QStringLiteral("Player.Open"),
             {{"item", QJsonObject{{"file", QStringLiteral("kodigui/match.mp4")}}}},
             [this](const QJsonObject &) {
            matchTvInfo_->append(QStringLiteral("[Команда открытия match.mp4 отправлена Kodi]"));
        });
    }

    void refreshMatchTvSchedule() {
        matchTvInfo_->clear();
        matchTvInfo_->append(QStringLiteral("[Загрузка https://matchtv.ru/on-air...]"));
        QNetworkRequest request(QUrl(QStringLiteral("https://matchtv.ru/on-air")));
        request.setRawHeader("User-Agent",
            "Mozilla/5.0 (Linux; Android 15) AppleWebKit/537.36 Chrome/131.0 Mobile Safari/537.36");
        request.setTransferTimeout(15000);
        auto *reply = network_->get(request);
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            const QByteArray body = reply->readAll();
            const auto error = reply->error();
            const QString errorText = reply->errorString();
            const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            reply->deleteLater();
            if (error != QNetworkReply::NoError || statusCode < 200 || statusCode >= 300) {
                matchTvInfo_->append(QStringLiteral("[Не удалось загрузить программу: %1, HTTP %2]")
                    .arg(errorText).arg(statusCode));
                return;
            }
            const QString html = QString::fromUtf8(body);
            auto plainText = [](QString fragment) {
                fragment.remove(QRegularExpression(QStringLiteral("<script\\b[^>]*>[\\s\\S]*?</script>"),
                                                   QRegularExpression::CaseInsensitiveOption));
                fragment.remove(QRegularExpression(QStringLiteral("<style\\b[^>]*>[\\s\\S]*?</style>"),
                                                   QRegularExpression::CaseInsensitiveOption));
                fragment.replace(QRegularExpression(QStringLiteral("<[^>]+>")), QStringLiteral(" "));
                QTextDocument document;
                document.setHtml(fragment);
                return document.toPlainText().simplified();
            };
            const QString currentHtml = QRegularExpression(
                QStringLiteral("<div[^>]*class=[\\\"'][^\\\"']*b-onair-now__title[^\\\"']*[\\\"'][^>]*>([\\s\\S]*?)</div>"),
                QRegularExpression::CaseInsensitiveOption).match(html).captured(1);
            if (!currentHtml.isEmpty())
                matchTvInfo_->append(QStringLiteral("Сейчас идёт: ") + plainText(currentHtml));
            QRegularExpression timeRe(QStringLiteral("class=[\\\"'][^\\\"']*b-onair-schedule__time[^\\\"']*[\\\"'][^>]*>([\\s\\S]*?)</div>"),
                                      QRegularExpression::CaseInsensitiveOption);
            QRegularExpression titleRe(QStringLiteral("class=[\\\"'][^\\\"']*b-onair-schedule__title[^\\\"']*[\\\"'][^>]*>([\\s\\S]*?)</div>"),
                                       QRegularExpression::CaseInsensitiveOption);
            auto times = timeRe.globalMatch(html);
            auto titles = titleRe.globalMatch(html);
            QStringList timeValues, titleValues;
            while (times.hasNext()) timeValues.append(plainText(times.next().captured(1)));
            while (titles.hasNext()) titleValues.append(plainText(titles.next().captured(1)));
            const int count = qMin(3, qMin(timeValues.size(), titleValues.size()));
            if (count > 0) {
                matchTvInfo_->append(QStringLiteral("Текущая и ближайшие программы:"));
                for (int i = 0; i < count; ++i)
                    matchTvInfo_->append(timeValues.at(i) + QStringLiteral(" — ") + titleValues.at(i));
            } else if (currentHtml.isEmpty()) {
                const QString fallback = plainText(html);
                if (fallback.contains(QStringLiteral("Прямой эфир"), Qt::CaseInsensitive) ||
                    fallback.contains(QStringLiteral("Все на Матч"), Qt::CaseInsensitive)) {
                    matchTvInfo_->append(fallback.left(1400));
                } else {
                    matchTvInfo_->append(QStringLiteral("[Информация о текущем эфире не найдена: структура страницы могла измениться]"));
                }
            }
        });
    }

    QString sshFingerprintKey() const {
        const QByteArray encoded = sshHost_->text().trimmed().toUtf8().toBase64(QByteArray::Base64UrlEncoding |
                                                                                QByteArray::OmitTrailingEquals);
        return QStringLiteral("ssh/knownHosts/") + QString::fromLatin1(encoded) +
               QStringLiteral("_") + QString::number(sshPort_->value());
    }

    void runSshCommand(bool testConnection) {
        if (sshBusy_)
            return;
        const QString host = sshHost_->text().trimmed();
        const QString user = sshUser_->text().trimmed();
        const QString password = sshPassword_->text();
        const int port = sshPort_->value();
        const QString command = testConnection
            ? QStringLiteral("printf 'KODIGUI_SSH_OK\\n'")
            : sshCommand_->text().trimmed();
        if (host.isEmpty() || user.isEmpty() || password.isEmpty() ||
            (!testConnection && command.isEmpty())) {
            QMessageBox::warning(this, QStringLiteral("SSH"),
                QStringLiteral("Укажите адрес, пользователя, пароль и команду."));
            return;
        }

        QSettings settings(QStringLiteral("definitly486"), QStringLiteral("KodiGuiAndroid"));
        settings.setValue("ssh/host", host);
        settings.setValue("ssh/port", port);
        settings.setValue("ssh/user", user);
        settings.sync();
        const QString fingerprintKey = sshFingerprintKey();
        const QString expectedFingerprint = settings.value(fingerprintKey).toString();
        sshBusy_ = true;
        sshTestButton_->setEnabled(false);
        sshRunButton_->setEnabled(false);
        sshOutput_->setPlainText(QStringLiteral("Подключение по SSH..."));

        QPointer<KodiRemote> safeThis(this);
        QThread *worker = QThread::create([safeThis, host, user, password, command,
                                           expectedFingerprint, fingerprintKey, testConnection, port] {
            const SshResult result = executeSsh(host, port, user, password, expectedFingerprint, command);
            if (!safeThis)
                return;
            QMetaObject::invokeMethod(safeThis, [safeThis, result, fingerprintKey, testConnection] {
                if (!safeThis)
                    return;
                safeThis->sshBusy_ = false;
                safeThis->sshTestButton_->setEnabled(true);
                safeThis->sshRunButton_->setEnabled(true);
                if (result.needsTrust) {
                    const QString prompt = QStringLiteral(
                        "Новый SSH host key для этого адреса:\n\n%1\n\n"
                        "Сверьте fingerprint с администратором сервера. Доверять этому ключу?")
                        .arg(result.fingerprint);
                    if (QMessageBox::question(safeThis, QStringLiteral("Проверка SSH host key"), prompt)
                        == QMessageBox::Yes) {
                        QSettings settings(QStringLiteral("definitly486"), QStringLiteral("KodiGuiAndroid"));
                        settings.setValue(fingerprintKey, result.fingerprint);
                        settings.sync();
                        safeThis->sshOutput_->setPlainText(
                            QStringLiteral("Fingerprint сохранён. Повторная проверка SSH-аутентификации..."));
                        safeThis->runSshCommand(testConnection);
                    } else {
                        safeThis->sshOutput_->setPlainText(QStringLiteral("Подключение отменено: host key не принят."));
                    }
                    return;
                }
                if (!result.ok) {
                    safeThis->sshOutput_->setPlainText(QStringLiteral("Ошибка SSH: ") + result.error);
                    return;
                }
                safeThis->sshOutput_->setPlainText(
                    QStringLiteral("Fingerprint: %1\nКод завершения: %2\n\n%3")
                        .arg(result.fingerprint).arg(result.exitCode).arg(result.output));
            }, Qt::QueuedConnection);
        });
        connect(worker, &QThread::finished, worker, &QObject::deleteLater);
        worker->start();
    }

    void setStatus(const QString &text,const QString &color) { status_->setText(text); status_->setStyleSheet(QStringLiteral("font-weight:600;color:%1;").arg(color)); }
    QUrl endpoint() const {
        QString h=host_->text().trimmed();
        if(h.startsWith("http://")) h=h.mid(7); else if(h.startsWith("https://")) h=h.mid(8);
        const int slash=h.indexOf('/'); if(slash>=0) h=h.left(slash);
        return QUrl(QStringLiteral("http://%1:%2/jsonrpc").arg(h).arg(port_->value()));
    }
    void call(const QString &method,const QJsonObject &params={},std::function<void(const QJsonObject&)> done={}) {
        if(host_->text().trimmed().isEmpty()){setStatus(QStringLiteral("Укажи адрес Kodi"),"#ffbd69");return;}
        QJsonObject payload{{"jsonrpc","2.0"},{"id",requestId_++},{"method",method}};
        if(!params.isEmpty()) payload.insert("params",params);
        QNetworkRequest req(endpoint()); req.setHeader(QNetworkRequest::ContentTypeHeader,"application/json"); req.setTransferTimeout(8000);
        if(!user_->text().isEmpty()) {
            const QByteArray credentials=(user_->text()+":"+password_->text()).toUtf8().toBase64();
            req.setRawHeader("Authorization","Basic "+credentials);
        }
        auto *reply=network_->post(req,QJsonDocument(payload).toJson(QJsonDocument::Compact));
        connect(reply,&QNetworkReply::finished,this,[this,reply,done]{
            const auto body=reply->readAll(); const auto error=reply->error(); const auto errorText=reply->errorString(); reply->deleteLater();
            if(error!=QNetworkReply::NoError){setStatus(QStringLiteral("Нет связи: ")+errorText,"#ff7777");return;}
            QJsonParseError parse{}; const auto doc=QJsonDocument::fromJson(body,&parse);
            if(parse.error!=QJsonParseError::NoError || !doc.isObject()){setStatus(QStringLiteral("Некорректный ответ Kodi"),"#ff7777");return;}
            const auto obj=doc.object();
            if(obj.contains("error")){setStatus(QStringLiteral("Ошибка Kodi: ")+obj.value("error").toObject().value("message").toString(),"#ff7777");return;}
            setStatus(QStringLiteral("Подключено"),"#62d995");
            if(done) done(obj);
        });
    }
    void inputAction(const QString &action){call(QStringLiteral("Input.ExecuteAction"),{{"action",action}});}
    void activePlayerAction(const QString &method){
        call(QStringLiteral("Player.GetActivePlayers"),{},[this,method](const QJsonObject &obj){
            const auto players=obj.value("result").toArray();
            if(players.isEmpty()){setStatus(QStringLiteral("Нет активного плеера"),"#ffbd69");return;}
            const int id=players.first().toObject().value("playerid").toInt();
            call(method,{{"playerid",id}});
        });
    }
    void refreshNowPlaying(){
        call(QStringLiteral("Player.GetActivePlayers"),{},[this](const QJsonObject &obj){
            const auto players=obj.value("result").toArray();
            if(players.isEmpty()){nowPlaying_->setText(QStringLiteral("Сейчас ничего не воспроизводится"));return;}
            const int id=players.first().toObject().value("playerid").toInt();
            call(QStringLiteral("Player.GetItem"),{{"playerid",id},{"properties",QJsonArray{"title","artist","album","showtitle","season","episode"}}},[this](const QJsonObject &item){
                const auto data=item.value("result").toObject().value("item").toObject();
                QString title=data.value("title").toString();
                if(title.isEmpty()) title=data.value("label").toString();
                QStringList artists;
                for (const auto &value : data.value("artist").toArray()) artists.append(value.toString());
                const QString artist=artists.join(QStringLiteral(", "));
                nowPlaying_->setText(artist.isEmpty()?title:title+QStringLiteral("\n")+artist);
            });
        });
    }
    void loadSettings(){
        QSettings s(QStringLiteral("definitly486"),QStringLiteral("KodiGuiAndroid"));
        host_->setText(s.value("host",QStringLiteral("192.168.8.45")).toString());
        port_->setValue(s.value("port",8081).toInt());
        user_->setText(s.value("user").toString());
        password_->clear();
        sshHost_->setText(s.value("ssh/host",QStringLiteral("192.168.8.45")).toString());
        sshPort_->setValue(s.value("ssh/port",22).toInt());
        sshUser_->setText(s.value("ssh/user",QStringLiteral("pi")).toString());
        sshPassword_->clear();
    }
    void saveSettings(){
        QSettings s(QStringLiteral("definitly486"),QStringLiteral("KodiGuiAndroid"));
        s.setValue("host",host_->text().trimmed());
        s.setValue("port",port_->value());
        s.setValue("user",user_->text());
        // Do not persist either Kodi or SSH passwords in an unencrypted settings file.
        s.setValue("ssh/host",sshHost_->text().trimmed());
        s.setValue("ssh/port",sshPort_->value());
        s.setValue("ssh/user",sshUser_->text().trimmed());
    }
};

#include "main.moc"

int main(int argc,char **argv){QApplication app(argc,argv);app.setOrganizationName(QStringLiteral("definitly486"));app.setApplicationName(QStringLiteral("KodiGuiAndroid"));KodiRemote window;window.show();return app.exec();}
