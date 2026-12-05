add_library(lib
    cli.c
    log.c
    bits.c
    bytes.c

    mem/align.c
    mem/arena.c
    mem/mfile.c
    mem/memory.c
    mem/array.c
    mem/pool.c
    mem/buffer.c
    mem/slice.c
    mem/reader.c

    sys/sockets.c
    sys/polling.c

    net/ioi.c
    net/server.c
    net/client.c
    net/echo.c
    net/url.c
    net/http.c
    net/tls.c

    maths/minmax.c
    maths/bigint.c

    crypto/hash.c
    crypto/sha.c
    crypto/hmac.c
    crypto/hkdf.c
    crypto/aes.c
    crypto/ec.c
    crypto/mc.c
    crypto/x25519.c
)

target_include_directories(lib PRIVATE "${CMAKE_SOURCE_DIR}/src")