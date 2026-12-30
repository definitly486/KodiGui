# Maintainer: definitly486
pkgname=kodigui
pkgver=1.0.0
pkgrel=2
pkgdesc="Qt 6 desktop application for Kodi and streaming workflows, with bundled Widevine CDM"
arch=('x86_64')
url="https://github.com/definitly486/KodiGui"
license=('unknown')
depends=(
  'qt6-base'
  'qt6-webengine'
  'libssh2'
  'streamlink'
  'openssh'
  'python'
)
makedepends=('git' 'qt6-base' 'qt6-webengine' 'libssh2' 'pkgconf')
optdepends=(
  'ffmpeg: media conversion and stream processing'
  'yt-dlp: additional streaming workflows'
)
source=("KodiGui::git+https://github.com/definitly486/KodiGui.git#commit=59769a1bad742c3b8b7995e8d7840404b8e00d7b")
sha256sums=('SKIP')

build() {
  cd "$srcdir/KodiGui"
  qmake6 kodigui.pro
  make -j"$(nproc)"
}

package() {
  cd "$srcdir/KodiGui"

  install -Dm755 kodigui "$pkgdir/usr/lib/kodigui/kodigui"

  # Keep the CDM beside the real executable: main.cpp resolves /proc/self/exe,
  # then looks for libwidevinecdm/linux/libwidevinecdm.so relative to it.
  install -Dm755 libwidevinecdm/linux/libwidevinecdm.so \
    "$pkgdir/usr/lib/kodigui/libwidevinecdm/linux/libwidevinecdm.so"

  # Scalable desktop icon.
  install -Dm644 "$srcdir/../icons/kodigui.svg" \
    "$pkgdir/usr/share/icons/hicolor/scalable/apps/kodigui.svg"

  install -d "$pkgdir/usr/share/applications"
  cat > "$pkgdir/usr/share/applications/kodigui.desktop" <<'DESKTOP'
[Desktop Entry]
Version=1.0
Type=Application
Name=KodiGui
GenericName=Kodi Remote Control
Comment=Control Kodi and manage streaming workflows
Exec=kodigui
Icon=kodigui
Terminal=false
Categories=AudioVideo;Video;Player;
StartupNotify=true
StartupWMClass=kodigui
DESKTOP
  install -Dm644 README.md "$pkgdir/usr/share/doc/kodigui/README.md"
  install -Dm644 match_now.py "$pkgdir/usr/lib/kodigui/match_now.py"

  install -d "$pkgdir/usr/bin"
  ln -s /usr/lib/kodigui/kodigui "$pkgdir/usr/bin/kodigui"
}
