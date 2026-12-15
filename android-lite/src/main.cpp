#include <QApplication>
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
#include <QTimer>
#include <QDateTime>
#include <QStringList>
#include <QScrollArea>
#include <QByteArray>
#include <QFont>
#include <QFrame>
#include <functional>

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
        layout->addStretch();
        auto *foot = new QLabel(QStringLiteral("Android Lite • управление через Kodi JSON-RPC"));
        foot->setStyleSheet(QStringLiteral("color:#7f8da3;font-size:12px;")); layout->addWidget(foot);
        auto *scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(root);
        setCentralWidget(scroll);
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
    void loadSettings(){QSettings s(QStringLiteral("definitly486"),QStringLiteral("KodiGuiAndroid"));host_->setText(s.value("host",QStringLiteral("192.168.8.45")).toString());port_->setValue(s.value("port",8081).toInt());user_->setText(s.value("user").toString());password_->clear();}
    void saveSettings(){
        QSettings s(QStringLiteral("definitly486"),QStringLiteral("KodiGuiAndroid"));
        s.setValue("host",host_->text().trimmed());
        s.setValue("port",port_->value());
        s.setValue("user",user_->text());
        // Do not persist the Kodi password in an unencrypted settings file.
    }
};

#include "main.moc"

int main(int argc,char **argv){QApplication app(argc,argv);app.setOrganizationName(QStringLiteral("definitly486"));app.setApplicationName(QStringLiteral("KodiGuiAndroid"));KodiRemote window;window.show();return app.exec();}
