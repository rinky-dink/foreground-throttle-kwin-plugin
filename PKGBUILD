# Maintainer: Roman Leonov <RomanLeo158@gmail.com>

pkgname=foreground-throttle-kwin-plugin
pkgver=1.1
pkgrel=1
epoch=
pkgdesc="KWin effect to throttle CPU of background game windows via cgroups v2"
arch=('x86_64')
url="https://github.com/rinky-dink/foreground-throttle-kwin-plugin"
license=('MIT')
depends=(
    'kwin6'
    'kwindowsystem6'
    'kconfig6'
    'kcoreaddons6'
    'ki18n6'
    'qt6-declarative'
)
makedepends=(
    'cmake'
    'extra-cmake-modules'
    'gcc'
    'gettext'
)
source=("${pkgname}-${pkgver}.tar.gz::${url}/archive/v${pkgver}.tar.gz")
sha256sums=('9b9951f23b3ef8b77cae9bd54203f18751803c1004cc89d45a05dd32dbbcdcef')
options=('!emptydirs')

build() {
    cmake -B build \
        -DCMAKE_INSTALL_PREFIX=/usr \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_KCM=ON
    cmake --build build
}

package() {
    DESTDIR="${pkgdir}" cmake --install build
}
