# libssh2 is built statically by 3rdparty/build-libssh2.sh; OpenSSL 3 and zlib come from the system.
LIBSSH2_PREFIX = $$PWD/prefix
INCLUDEPATH += $$LIBSSH2_PREFIX/include
LIBS += $$LIBSSH2_PREFIX/lib/libssh2.a -lssl -lcrypto -lz
PRE_TARGETDEPS += $$LIBSSH2_PREFIX/lib/libssh2.a
