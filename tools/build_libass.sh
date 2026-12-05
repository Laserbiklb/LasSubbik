#!/bin/sh
# Сборка lassubbik/bin/libass.dll под Windows x64 на Linux (Ubuntu): mingw-w64, meson, ninja, nasm.
set -e
W=${W:-/tmp/lb}; mkdir -p $W/src $W/prefix; cd $W/src
git clone -q --depth 1 --branch 0.17.4 https://github.com/libass/libass.git
git clone -q --depth 1 --branch v1.0.16 https://github.com/fribidi/fribidi.git
git clone -q --depth 1 --branch 11.2.1 https://github.com/harfbuzz/harfbuzz.git
git clone -q --depth 1 --branch VER-2-13-3 https://github.com/freetype/freetype.git
cat > $W/cross.ini <<EOT
[binaries]
c = 'x86_64-w64-mingw32-gcc'
cpp = 'x86_64-w64-mingw32-g++'
ar = 'x86_64-w64-mingw32-ar'
strip = 'x86_64-w64-mingw32-strip'
windres = 'x86_64-w64-mingw32-windres'
pkg-config = 'pkg-config'
nasm = 'nasm'
[host_machine]
system = 'windows'
cpu_family = 'x86_64'
cpu = 'x86_64'
endian = 'little'
[built-in options]
c_args = ['-O2']
cpp_args = ['-O2']
c_link_args = ['-static-libgcc']
cpp_link_args = ['-static-libgcc', '-static-libstdc++']
EOT
export PKG_CONFIG_LIBDIR=$W/prefix/lib/pkgconfig PKG_CONFIG_PATH=$W/prefix/lib/pkgconfig
b() { n=$1; shift; (cd $n && meson setup build --cross-file $W/cross.ini --prefix $W/prefix --default-library=static --buildtype=release "$@" && ninja -C build install); }
b fribidi -Ddocs=false -Dtests=false -Dbin=false
b freetype -Dharfbuzz=disabled -Dpng=disabled -Dzlib=disabled -Dbzip2=disabled -Dbrotli=disabled
b harfbuzz -Dtests=disabled -Ddocs=disabled -Dglib=disabled -Dgobject=disabled -Dcairo=disabled -Dicu=disabled -Dfreetype=enabled -Dutilities=disabled -Dintrospection=disabled
cd libass
meson setup build --cross-file $W/cross.ini --prefix $W/prefix --default-library=shared --buildtype=release \
  -Ddirectwrite=enabled -Dfontconfig=disabled -Dasm=enabled -Dlibunibreak=disabled -Dtest=disabled -Dcompare=disabled \
  -Dprofile=disabled -Dfuzz=disabled -Dcheckasm=disabled --prefer-static -Dc_link_args="['-static-libgcc','-static-libstdc++','-static']"
ninja -C build
x86_64-w64-mingw32-strip -o libass.dll build/libass/libass-9.dll
echo "готово: $W/src/libass/libass.dll"
