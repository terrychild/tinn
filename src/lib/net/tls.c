#include "lib/net/tls.h"
#include "lib/mem/memory.h"
#include "lib/mem/buffer.h"
#include "lib/mem/slice.h"
#include "lib/mem/reader.h"
#include "lib/crypto/x25519.h"
#include "lib/crypto/hash.h"
#include "lib/crypto/hmac.h"
#include "lib/crypto/hkdf.h"
#include "lib/crypto/aes.h"
#include "lib/macros.h"
#include "lib/bytes.h"
#include "lib/log.h"

#include <string.h>
#include "lib/maths/bigint.h"

static Slice hkdfExpandLabel(Memory* mem, HashAlgorithm hash_algorithm, const Slice secret, const char* label, const Slice context, Size length) {
    ScratchMemory scratch = scratchMemory(mem);

    Size label_length = 6 + strlen(label);

    Buffer* buf = bufNew(scratch.mem, 3 + label_length + context.length);
    bufAppendBE16(buf, length);
    bufAppendBE8(buf, label_length);
    bufAppend(buf, "tls13 %s", label);
    bufAppendBE8(buf, context.length);
    bufAppend(buf, context);

    Slice key_material = hkdfExpand(mem, hash_algorithm, secret, bufAsSlice(buf), length);

    scratchRelease(scratch);

    return key_material;
}

static Slice deriveSecret(Memory* mem, HashAlgorithm hash_algorithm, const Slice secret, const char* label, const Slice messages) {
    ScratchMemory scratch = scratchMemory(mem);
    Slice new_secret = hkdfExpandLabel(mem, hash_algorithm, secret, label, hash(scratch.mem, hash_algorithm, messages), hashes[hash_algorithm].length);
    scratchRelease(scratch);
    return new_secret;
}

// TLS enums
typedef enum:U16 {
    TLS_1_0 = 0x0301,
    TLS_1_1 = 0x0302,
    TLS_1_2 = 0x0303,
    TLS_1_3 = 0x0304,
} Version;

typedef enum:U8 {
	INVALID = 0,
    CHANGE_CIPHER_SPEC = 20,
    ALERT = 21,
    HANDSHAKE = 22,
    APPLICATION_DATA = 23,
} ContentType;

typedef enum:U8 {
    WARNING = 1,
    FATAL = 2,
} AlertLevel;

typedef enum:U8 {
    CLOSE_NOTIFY = 0,
    UNEXPECTED_MESSAGE = 10,
    BAD_RECORD_MAC = 20,
    RECORD_OVERFLOW = 22,
    HANDSHAKE_FAILURE = 40,
    BAD_CERTIFICATE = 42,
    UNSUPPORTED_CERTIFICATE = 43,
    CERTIFICATE_REVOKED = 44,
    CERTIFICATE_EXPIRED = 45,
    CERTIFICATE_UNKNOWN = 46,
    ILLEGAL_PARAMETER = 47,
    UNKNOWN_CA = 48,
    ACCESS_DENIED = 49,
    DECODE_ERROR = 50,
    DECRYPT_ERROR = 51,
    PROTOCOL_VERSION = 70,
    INSUFFICIENT_SECURITY = 71,
    INTERNAL_ERROR = 80,
    INAPPROPRIATE_FALLBACK = 86,
    USER_CANCELED = 90,
    MISSING_EXTENSION = 109,
    UNSUPPORTED_EXTENSION = 110,
    UNRECOGNIZED_NAME = 112,
    BAD_CERTIFICATE_STATUS_RESPONSE = 113,
    UNKNOWN_PSK_IDENTITY = 115,
    CERTIFICATE_REQUIRED = 116,
    GENERAL_ERROR = 117,
    NO_APPLICATION_PROTOCOL = 120,
    OK = 255,
} AlertDescription;

typedef enum:U8 {
    CLIENT_HELLO = 1,
    SERVER_HELLO = 2,
    NEW_SESSION_TICKET = 4,
    END_OF_EARLY_DATA = 5,
    ENCRYPTED_EXTENSIONS = 8,
    CERTIFICATE = 11,
    CERTIFICATE_REQUEST = 13,
    CERTIFICATE_VERIFY = 15,
    FINISHED = 20,
    KEY_UPDATE = 24,
    MESSAGE_HASH = 254,
} HandshakeType;

typedef enum:U16 {
    /*AES_128_GCM_SHA256 = 0x1301,*/
    AES_256_GCM_SHA384 = 0x1302/*,
    CHACHA20_POLY1305_SHA256 = 0x1303,
    AES_128_CCM_SHA256 = 0x1304,
    AES_128_CCM_8_SHA256 = 0x1305,*/
} CipherSuite;

typedef enum:U16 {
    SERVER_NAME = 0,
    SUPPORTED_GROUPS = 10,
    SIGNATURE_ALGORITHMS = 13,
    SUPPORTED_VERSIONS = 43,
    COOKIE = 44,
    SIGNATURE_ALGORITHMS_CERT = 50,
    KEY_SHARE = 51,
} ExtensionType;

typedef enum:U16 {
    RSA_PKCS1_SHA256 = 0x0401,
    ECDSA_SECP256R1_SHA256 = 0x0403,
    RSA_PSS_RSAE_SHA256 = 0x0804,
} SignatureAlgorithm;

typedef enum:U16 {
    /*SECP256R1 = 0x0017,*/
    X25519 = 0x001D,
} NamedGroup;

// TLS stucts
typedef struct {
    ContentType type;
    Version legacy_version;
    U16 length;
    U8 fragment[];
} Record;

typedef struct {
    AlertLevel level;
    AlertDescription description;
} Alert;

typedef struct {
    Slice client_random;
    Slice legacy_session_id;
    CipherSuite cipher_suite;
    Slice server_name;
    Version version;
    //cookies
    SignatureAlgorithm signature_algorithum;
    SignatureAlgorithm certificate_algorithum;
    NamedGroup group;
    BigInt* client_public_key;

    U8 server_random[32];
    BigInt* server_private_key;
    BigInt* server_public_key;
    Slice server_public_key_encoded;
    BigInt* shared_secret;

    Slice server_secret;
    Slice server_key;
    Slice server_iv;
    U64 records_sent;
} Handshake;

// Connection state
typedef enum {
    START,
    WAIT,
    CONNECTED,

    RESTART,
    CLOSE,
} ConnectionStatus;

typedef struct {
    ServerOutbound server;
    Memory* exchange_mem;
    ConnectionStatus status;

    Hash* transcript_hash;

    Handshake handshake;
} Connection;

// Alerts
static void sendError(Connection* conn, AlertDescription description) {
    Buffer* buf = bufNew(conn->exchange_mem, sizeof(Record) + sizeof(Alert));
    bufAppendBE8(buf, ALERT);
    bufAppendBE16(buf, TLS_1_2);
    bufAppendBE16(buf, sizeof(Alert));

    bufAppendBE8(buf, FATAL);
    bufAppendBE8(buf, description);

    conn->status = CLOSE;
    serverSend(conn->server, bufAsSlice(buf));
}

static void sendClose(Connection* conn) {
    Buffer* buf = bufNew(conn->exchange_mem, sizeof(Record) + sizeof(Alert));
    bufAppendBE8(buf, ALERT);
    bufAppendBE16(buf, TLS_1_2);
    bufAppendBE16(buf, sizeof(Alert));

    bufAppendBE8(buf, WARNING);
    bufAppendBE8(buf, CLOSE_NOTIFY);

    serverSend(conn->server, bufAsSlice(buf));
}

static void decodeAlert(Connection* conn, Slice fragment) {
    Reader reader = readerFromSlice(fragment);

    Alert alert;
    alert.level = readBE8(&reader);
    alert.description = readBE8(&reader);

    WARN("TLS Alert: %d - %d", alert.level, alert.description);

    if (alert.description == CLOSE_NOTIFY) {
        conn->status = CLOSE;
        sendClose(conn);
    }
}

// change spec
static void sendChangeCipherSpec(Connection* conn) {
    Buffer* buf = bufNew(conn->exchange_mem, sizeof(Record) + 1);
    bufAppendBE8(buf, CHANGE_CIPHER_SPEC);
    bufAppendBE16(buf, TLS_1_2);
    bufAppendBE16(buf, 1);

    bufAppendBE8(buf, 1);

    serverSend(conn->server, bufAsSlice(buf));
}

// encrypted records
static void generateIV(U8 dest[12], U8 source[12], U64 n) {
    memcpy(dest, source, 12);
    for (int i=11; i>=4; i--) {
        dest[i] ^= n & 0xFF;
        n >>= 8;
    }
}
static void sendEncryptedRecord(Connection* conn, Slice plain_text) {
    Buffer* buf = bufNew(conn->exchange_mem, KiB(4));

    // record
    bufAppendBE8(buf, APPLICATION_DATA);
    bufAppendBE16(buf, TLS_1_2);
    bufAppendBE16(buf, plain_text.length + 16); //TODO: is it always a 16 btye auth tag?

    // generate iv
    U8 iv[12];
    generateIV(iv, conn->handshake.server_iv.start, conn->handshake.records_sent++);

    // encrypt data
    bufAppend(buf, aes_gcs_encrypt(conn->exchange_mem, conn->handshake.server_key, sliceNew(iv, 12), plain_text, bufAsSlice(buf)));

    // send
    serverSend(conn->server, bufAsSlice(buf));
}

// server extensions
static void sendServerExtensions(Connection* conn) {
    Buffer* buf = bufNew(conn->exchange_mem, KiB(4));

    // handshake header
    bufAppendBE8(buf, ENCRYPTED_EXTENSIONS);
    Size handshake_size_offset = bufReserve(buf, 3);

    // Extensions
    bufAppendBE16(buf, 0);

    // update sizes
    bufSetBE24(buf, handshake_size_offset, buf->length - handshake_size_offset - 3);

    // update transcript hash
    hashAdd(conn->transcript_hash, bufAsSlice(buf));

    // content type
    bufAppendBE8(buf, HANDSHAKE);

    sendEncryptedRecord(conn, bufAsSlice(buf));
}

// certificates
static void sendCertificates(Connection* conn) {
    Buffer* buf = bufNew(conn->exchange_mem, KiB(4));

    // handshake header
    bufAppendBE8(buf, CERTIFICATE);
    Size handshake_size_offset = bufReserve(buf, 3);

    // request context
    bufAppendBE8(buf, 0);

    // certificates length
    Size certificates_size_offset = bufReserve(buf, 3);

    // certificate
    Size certificate_size_offset = bufReserve(buf, 3);
    bufAppendHex(buf, "3082032130820209a0030201020208155a92adc2048f90300d06092a864886f70d01010b05003022310b300906035504061302555331133011060355040a130a4578616d706c65204341301e170d3138313030353031333831375a170d3139313030353031333831375a302b310b3009060355040613025553311c301a060355040313136578616d706c652e756c666865696d2e6e657430820122300d06092a864886f70d01010105000382010f003082010a0282010100c4803606bae7476b089404eca7b691043ff792bc19eefb7d74d7a80d001e7b4b3a4ae60fe8c071fc73e7024c0dbcf4bdd11d396bba70464a13e94af83df3e10959547bc955fb412da3765211e1f3dc776caa53376eca3aecbec3aab73b31d56cb6529c8098bcc9e02818e20bf7f8a03afd1704509ece79bd9f39f1ea69ec47972e830fb5ca95de95a1e60422d5eebe527954a1e7bf8a86f6466d0d9f16951a4cf7a04692595c1352f2549e5afb4ebfd77a37950144e4c026874c653e407d7d23074401f484ffd08f7a1fa05210d1f4f0d5ce79702932e2cabe701fdfad6b4bb71101f44bad666a11130fe2ee829e4d029dc91cdd6716dbb9061886edc1ba94210203010001a3523050300e0603551d0f0101ff0404030205a0301d0603551d250416301406082b0601050507030206082b06010505070301301f0603551d23041830168014894fde5bcc69e252cf3ea300dfb197b81de1c146300d06092a864886f70d01010b05000382010100591645a69a2e3779e4f6dd271aba1c0bfd6cd75599b5e7c36e533eff3659084324c9e7a504079d39e0d42987ffe3ebdd09c1cf1d914455870b571dd19bdf1d24f8bb9a11fe80fd592ba0398cde11e2651e618ce598fa96e5372eef3d248afde17463ebbfabb8e4d1ab502a54ec0064e92f7819660d3f27cf209e667fce5ae2e4ac99c7c93818f8b2510722dfed97f32e3e9349d4c66c9ea6396d744462a06b42c6d5ba688eac3a017bddfc8e2cfcad27cb69d3ccdca280414465d3ae348ce0f34ab2fb9c618371312b191041641c237f11a5d65c844f0404849938712b959ed685bc5c5dd645ed19909473402926dcb40e3469a15941e8e2cca84bb6084636a0");
    bufSetBE24(buf, certificate_size_offset, buf->length - certificate_size_offset - 3);

    // extensions
    bufAppendBE16(buf, 0);

    // update sizes
    bufSetBE24(buf, handshake_size_offset, buf->length - handshake_size_offset - 3);
    bufSetBE24(buf, certificates_size_offset, buf->length - certificates_size_offset - 3);

    // update transcript hash
    hashAdd(conn->transcript_hash, bufAsSlice(buf));

    // content type
    bufAppendBE8(buf, HANDSHAKE);

    sendEncryptedRecord(conn, bufAsSlice(buf));

    // === certificate verify ===
    buf = bufNew(conn->exchange_mem, KiB(4));

    // handshake header
    bufAppendBE8(buf, CERTIFICATE_VERIFY);
    handshake_size_offset = bufReserve(buf, 3);

    // signature TODO: actually sign the transcript hash
    bufAppendHex(buf, "080401005cbb24c0409332daa920bbabbdb9bd50170be49cfbe0a4107fca6ffb1068e65f969e6de7d4f9e56038d67c69c031403a7a7c0bcc8683e65721a0c72cc6634019ad1d3ad265a812615ba36380372084f5daec7e63d3f4933f27227419a611034644dcdbc7be3e74ffac473faaadde8c2fc65f3265773e7e62de33861fa705d19c506e896c8d82f5bcf35fece259b71538115e9c8cfba62e49bb8474f58587b11b8ae317c633e9c76c791d466284ad9c4ff735a6d2e963b59bbca440a307091a1b4e46bcc7a2f9fb2f1c898ecb19918be4121d7e8ed04cd50c9a59e987980107bbbf299c232e7fdbe10a4cfdae5c891c96afdff94b54ccd2bc19d3cdaa6644859c");

    // update sizes
    bufSetBE24(buf, handshake_size_offset, buf->length - handshake_size_offset - 3);

    // update transcript hash
    hashAdd(conn->transcript_hash, bufAsSlice(buf));

    // content type
    bufAppendBE8(buf, HANDSHAKE);

    sendEncryptedRecord(conn, bufAsSlice(buf));
}

// server handshake finished
static void sendServerHandshakeFinished(Connection* conn) {
    Buffer* buf = bufNew(conn->exchange_mem, KiB(4));

    // handshake header
    bufAppendBE8(buf, FINISHED);
    Size handshake_size_offset = bufReserve(buf, 3);

    // Verify data
    Slice finished_key = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, conn->handshake.server_secret, "finished", sliceFromStr(""), hashes[SHA_2_384].length);
    bufAppend(buf, hmac(conn->exchange_mem, SHA_2_384, finished_key, hashPeek(conn->exchange_mem, conn->transcript_hash)));

    // update sizes
    bufSetBE24(buf, handshake_size_offset, buf->length - handshake_size_offset - 3);

    // update transcript hash
    hashAdd(conn->transcript_hash, bufAsSlice(buf));

    // content type
    bufAppendBE8(buf, HANDSHAKE);

    sendEncryptedRecord(conn, bufAsSlice(buf));
}

// TLS Handshake
static Slice sendServerHello(Connection* conn) {
    Buffer* buf = bufNew(conn->exchange_mem, KiB(4));

    // record
    bufAppendBE8(buf, HANDSHAKE);
    bufAppendBE16(buf, TLS_1_2);
    Size record_size_offset = bufReserve(buf, 2);

    // handshake header
    bufAppendBE8(buf, SERVER_HELLO);
    Size handshake_size_offset = bufReserve(buf, 3);

    // server version
    bufAppendBE16(buf, TLS_1_2);

    // server random
    bufAppend(buf, conn->handshake.server_random, 32);

    // session id
    bufAppendBE8(buf, conn->handshake.legacy_session_id.length);
    bufAppend(buf, conn->handshake.legacy_session_id);

    // cipher suite
    bufAppendBE16(buf, conn->handshake.cipher_suite);

    // legacy compression method
    bufAppendBE8(buf, 0);

    // extensions
    Size extensions_size_offset = bufReserve(buf, 2);

    // supported versions
    bufAppendBE16(buf, SUPPORTED_VERSIONS);
    bufAppendBE16(buf, 2);
    bufAppendBE16(buf, conn->handshake.version);

    // key share
    bufAppendBE16(buf, KEY_SHARE);
    bufAppendBE16(buf, conn->handshake.server_public_key_encoded.length + 4);
    bufAppendBE16(buf, conn->handshake.group);
    bufAppendBE16(buf, conn->handshake.server_public_key_encoded.length);
    bufAppend(buf, conn->handshake.server_public_key_encoded);

    // updates sizes
    bufSetBE16(buf, extensions_size_offset, buf->length - extensions_size_offset - 2);
    bufSetBE24(buf, handshake_size_offset, buf->length - handshake_size_offset - 3);
    bufSetBE16(buf, record_size_offset, buf->length - record_size_offset - 2);

    // send
    serverSend(conn->server, bufAsSlice(buf));
    return slice(buf, 5, -1);
}

static void decodeSupportedVersions(Connection* conn, Reader reader) {
    U8 length = readBE8(&reader);
    for (U8 i=0; i<length; i+=2) {
        Version version = readBE16(&reader);
        if (version == TLS_1_3) {
            conn->handshake.version = version;
            DEBUG("TLS version: %04X", version);
            return;
        }
    }
    sendError(conn, PROTOCOL_VERSION);
}

static void decodeCipherSuites(Connection* conn, Reader reader) {
    while (!readerEnd(&reader)) {
        CipherSuite suite = readBE16(&reader);
        switch (suite) {
            case AES_256_GCM_SHA384:
                conn->handshake.cipher_suite = suite;
                return;
        }
        DEBUG("unknown cipher suite: %04X", suite);
    }
}

static void decodeServerName(Connection* conn, Reader reader) {
    if (readBE16(&reader) != readerRemaining(&reader)) {
        ERROR("TLS Server Name - More than one specified");
        sendError(conn, ILLEGAL_PARAMETER);
        return;
    }

    if (readBE8(&reader) != 0) {
        ERROR("TLS Server Name - Invalid type");
        sendError(conn, ILLEGAL_PARAMETER);
        return;
    }

    U16 length = readBE16(&reader);
    if (length != readerRemaining(&reader)) {
        ERROR("TLS Server Name - Invalid length");
        sendError(conn, DECODE_ERROR);
        return;
    }

    conn->handshake.server_name = readSlice(&reader, length);
    DEBUG("TLS Server Name: %.*s", length, conn->handshake.server_name.start);
}

static void decodeCookie(Connection* conn, Reader reader) {
    DEBUG("TLS cookie length: %d", readBE16(&reader));
}

static void decodeSignatureAlgorithms(Connection* conn, bool cert, Reader reader) {
    U16 length = readBE16(&reader);
    for (U16 i=0; i<length; i+=2) {
        SignatureAlgorithm algorithum = readBE16(&reader);
        switch (algorithum) {
            case RSA_PKCS1_SHA256:
            case ECDSA_SECP256R1_SHA256:
            case RSA_PSS_RSAE_SHA256:
                if (cert) {
                    conn->handshake.certificate_algorithum = algorithum;
                } else {
                    conn->handshake.signature_algorithum = algorithum;
                }
                return;
        }
        DEBUG("unknown signature algorithum: %04X", algorithum);
    }
}

static void decodeSupportedGroups(Connection* conn, Reader reader) {
    U16 length = readBE16(&reader);
    for (U16 i=0; i<length; i+=2) {
        NamedGroup group = readBE16(&reader);
        switch (group) {
            case X25519:
                conn->handshake.group = group;
                return;
        }
        DEBUG("unknown group: %04X", group);
    }
}

static void decodeKeyShare(Connection* conn, Reader reader) {
    if (readBE16(&reader) != readerRemaining(&reader)) {
        ERROR("TLS Key Share - Invalid length");
        sendError(conn, DECODE_ERROR);
        return;
    }

    do {
        if (readBE16(&reader) == conn->handshake.group) {
            conn->handshake.client_public_key = biFromLESlice(conn->exchange_mem, readSlice(&reader, readBE16(&reader)));
            DEBUG("Client key");
            hexDump(biToLESlice(conn->exchange_mem, conn->handshake.client_public_key));
            return;
        }
    } while (!readerEnd(&reader));
}

static void decodeClientHello(Connection* conn, Slice client_hello, Slice message) {
    DEBUG("TLS Handshake - Client Hello");

    Reader reader = readerFromSlice(message);

    // legacy version
    Version legacy_version = readBE16(&reader);
    DEBUG("legacy version: %04X", legacy_version);
    if (legacy_version != TLS_1_2) {
        sendError(conn, PROTOCOL_VERSION);
        return;
    }

    // random data
    conn->handshake.client_random = readSlice(&reader, 32);
    DEBUG("Client random");
    hexDump(conn->handshake.client_random);

    // legacy session id
    U8 legacy_session_length = readBE8(&reader);
    conn->handshake.legacy_session_id = readSlice(&reader, legacy_session_length);
    DEBUG("legacy session length: %d", legacy_session_length);
    hexDump(conn->handshake.legacy_session_id);

    // cipher suites
    decodeCipherSuites(conn, readReader(&reader, readBE16(&reader)));
    if (conn->handshake.cipher_suite == 0) {
        ERROR("Unable to find a matching cipher suite");
        sendError(conn, HANDSHAKE_FAILURE);
        return;
    }
    DEBUG("selected cipher suite: %04X", conn->handshake.cipher_suite);

    // legacy compression methods
    if (readBE8(&reader) != 1 || readBE8(&reader) != 0) {
        ERROR("Invalid compression method");
        sendError(conn, ILLEGAL_PARAMETER);
        return;
    }

    // extensions
    Reader key_share = {0};

    U16 extensions_length = readBE16(&reader);
    if (readerRemaining(&reader) != extensions_length) {
        ERROR("Invalid client hello length");
        sendError(conn, DECODE_ERROR);
        return;
    }

    while (!readerEnd(&reader)) {
        U16 extension_type = readBE16(&reader);
        Reader extension_reader = readReader(&reader, readBE16(&reader));
        switch (extension_type) {
            case SERVER_NAME:
                decodeServerName(conn, extension_reader);
                break;

            case SUPPORTED_VERSIONS:
                decodeSupportedVersions(conn, extension_reader);
                break;

            case COOKIE:
                decodeCookie(conn, extension_reader);
                break;

            case SIGNATURE_ALGORITHMS:
                decodeSignatureAlgorithms(conn, false, extension_reader);
                if (conn->handshake.signature_algorithum == 0) {
                    ERROR("Unable to find a matching signature algorithum");
                    sendError(conn, HANDSHAKE_FAILURE);
                    return;
                }
                DEBUG("selected signature algorithum: %04X", conn->handshake.signature_algorithum);
                break;

            case SIGNATURE_ALGORITHMS_CERT:
                decodeSignatureAlgorithms(conn, true, extension_reader);
                if (conn->handshake.certificate_algorithum == 0) {
                    ERROR("Unable to find a matching certificate algorithum");
                    sendError(conn, HANDSHAKE_FAILURE);
                    return;
                }
                DEBUG("selected certificate algorithum: %04X", conn->handshake.certificate_algorithum);
                break;

            case SUPPORTED_GROUPS:
                decodeSupportedGroups(conn, extension_reader);
                if (conn->handshake.group == 0) {
                    ERROR("Unable to find a matching named group");
                    sendError(conn, HANDSHAKE_FAILURE);
                    return;
                }
                DEBUG("selected group: %04X", conn->handshake.group);
                break;

            case KEY_SHARE:
                key_share = extension_reader;
                break;

            default:
                DEBUG("Unknown extension: %d", extension_type);
        }

        if (conn->status == CLOSE) {
            return;
        }
    }

    // validate extensions
    if (conn->handshake.version != TLS_1_3) {
        ERROR("Missing supported versions extension");
        sendError(conn, PROTOCOL_VERSION);
        return;
    }
    if (conn->handshake.signature_algorithum == 0) {
        ERROR("Missing signature algorithum");
        sendError(conn, MISSING_EXTENSION);
        return;
    }
    if (conn->handshake.certificate_algorithum == 0) {
        conn->handshake.certificate_algorithum = conn->handshake.signature_algorithum;
    }
    if (conn->handshake.group == 0) {
        ERROR("Missing supported groups");
        sendError(conn, MISSING_EXTENSION);
        return;
    }
    if (key_share.slice.length == 0) {
        ERROR("Missing key share");
        sendError(conn, MISSING_EXTENSION);
        return;
        // TODO: this should send a HelloRetryRequest insteadd
    }
    decodeKeyShare(conn, key_share);
    if (conn->status == CLOSE) {
        return;
    }
    if (conn->handshake.client_public_key == NULL) {
        ERROR("Unable to find a matching key");
        sendError(conn, MISSING_EXTENSION);
        return;
        // TODO: this should send a HelloRetryRequest insteadd
    }
    DEBUG("Key");
    hexDump(biToLESlice(conn->exchange_mem, conn->handshake.client_public_key));

    // server random
    //TODO:random(conn->handshake.server_random, 32);
    readHexStr(conn->handshake.server_random, 64, "707172737475767778797a7b7c7d7e7f808182838485868788898a8b8c8d8e8f");
    DEBUG("Server random");
    hexDump(sliceNew(conn->handshake.server_random, 32));

    // generate keys //TODO: base it on conn->handshake.group
    //TODO:conn->handshake.server_private_key = x25519PrivateKey(conn->exchange_mem);
    conn->handshake.server_private_key = biFromLESlice(conn->exchange_mem, sliceFromHex(conn->exchange_mem, "909192939495969798999a9b9c9d9e9fa0a1a2a3a4a5a6a7a8a9aaabacadaeaf"));
    conn->handshake.server_public_key = x25519PublicKey(conn->exchange_mem, conn->handshake.server_private_key);
    conn->handshake.server_public_key_encoded = slice(biToLESlice(conn->exchange_mem, conn->handshake.server_public_key), 0, 32);
    conn->handshake.shared_secret = x25519(conn->exchange_mem, conn->handshake.server_private_key, conn->handshake.client_public_key);
    DEBUG("Shared secret");
    hexDump(biToLESlice(conn->exchange_mem, conn->handshake.shared_secret));

    Slice server_hello = sendServerHello(conn);

    // compute key stuff
    conn->transcript_hash = hashNew(conn->exchange_mem, SHA_2_384);
    hashAdd(conn->transcript_hash, client_hello);
    hashAdd(conn->transcript_hash, server_hello);
    Slice hello_hash = hashPeek(conn->exchange_mem, conn->transcript_hash);
    DEBUG("Hello hash");
    hexDump(hello_hash);

    U8 zero_key[48] = {0};
    Slice early_secret = hkdfExtract(conn->exchange_mem, SHA_2_384, sliceFromHex(conn->exchange_mem, "00"), sliceNew(zero_key, 48));
    DEBUG("early_secret");
    hexDump(early_secret);

    Slice derived_secret = deriveSecret(conn->exchange_mem, SHA_2_384, early_secret, "derived", sliceFromStr(""));
    DEBUG("derived_secret");
    hexDump(derived_secret);

    Slice handshake_secret = hkdfExtract(conn->exchange_mem, SHA_2_384, derived_secret, biToLESlice(conn->exchange_mem, conn->handshake.shared_secret));
    DEBUG("handshake secret");
    hexDump(handshake_secret);

    conn->handshake.server_secret = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, handshake_secret, "s hs traffic", hello_hash, hashes[SHA_2_384].length);
    DEBUG("server handshake traffic secret");
    hexDump(conn->handshake.server_secret);

    Slice client_handshake_traffic_secret = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, handshake_secret, "c hs traffic", hello_hash, hashes[SHA_2_384].length);
    DEBUG("client handshake traffic secret");
    hexDump(client_handshake_traffic_secret);

    conn->handshake.server_key = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, conn->handshake.server_secret, "key", sliceFromStr(""), 32);
    DEBUG("server handshake key");
    hexDump(conn->handshake.server_key);

    conn->handshake.server_iv = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, conn->handshake.server_secret, "iv", sliceFromStr(""), 12);
    DEBUG("server handshake iv");
    hexDump(conn->handshake.server_iv);
    conn->handshake.records_sent = 0;

    Slice client_handshake_key = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, client_handshake_traffic_secret, "key", sliceFromStr(""), 32);
    DEBUG("client_handshake_key");
    hexDump(client_handshake_key);

    Slice client_handshake_iv = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, client_handshake_traffic_secret, "iv", sliceFromStr(""), 12);
    DEBUG("client_handshake_iv");
    hexDump(client_handshake_iv);

    // send next records
    sendChangeCipherSpec(conn);
    sendServerExtensions(conn);
    sendCertificates(conn);
    sendServerHandshakeFinished(conn);

    // compute application traffic secrets
    derived_secret = deriveSecret(conn->exchange_mem, SHA_2_384, handshake_secret, "derived", sliceFromStr(""));
    DEBUG("derived_secret");
    hexDump(derived_secret);

    Slice master_secret = hkdfExtract(conn->exchange_mem, SHA_2_384, derived_secret, sliceNew(zero_key, 48));
    DEBUG("master_secret");
    hexDump(master_secret);

    Slice hand_shake_hash = hashPeek(conn->exchange_mem, conn->transcript_hash);
    DEBUG("hand_shake_hash");
    hexDump(hand_shake_hash);

    Slice server_application_traffic_secret = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, master_secret, "s ap traffic", hand_shake_hash, 48);
    DEBUG("server application traffic secret");
    hexDump(server_application_traffic_secret);

    Slice client_application_traffic_secret = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, master_secret, "c ap traffic", hand_shake_hash, 48);
    DEBUG("client application traffic secret");
    hexDump(client_application_traffic_secret);

    Slice server_application_key = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, server_application_traffic_secret, "key", sliceFromStr(""), 32);
    DEBUG("server application key");
    hexDump(server_application_key);

    Slice client_application_key = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, client_application_traffic_secret, "key", sliceFromStr(""), 32);
    DEBUG("client application key");
    hexDump(client_application_key);

    Slice server_application_iv = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, server_application_traffic_secret, "iv", sliceFromStr(""), 12);
    DEBUG("server application iv");
    hexDump(server_application_iv);

    Slice client_application_iv = hkdfExpandLabel(conn->exchange_mem, SHA_2_384, client_application_traffic_secret, "iv", sliceFromStr(""), 12);
    DEBUG("client application iv");
    hexDump(client_application_iv);

    // wait for client finished
    conn->status = WAIT;
}

static void decodeHandshake(Connection* conn, Slice fragment) {
    Reader reader = readerFromSlice(fragment);
    do {
        HandshakeType type = readBE8(&reader);
        U32 length = readBE24(&reader);
        if (length > readerRemaining(&reader)) {
            //TODO: deal with headers that span multiple records
            ERROR("Invlaid handshake message length");
            sendError(conn, DECODE_ERROR);
            return;
        }
        Slice message = readSlice(&reader, length);

        switch (type) {
            case CLIENT_HELLO:
                decodeClientHello(conn, fragment, message);
                return;
            case SERVER_HELLO:
            case NEW_SESSION_TICKET:
            case END_OF_EARLY_DATA:
            case ENCRYPTED_EXTENSIONS:
            case CERTIFICATE:
            case CERTIFICATE_REQUEST:
            case CERTIFICATE_VERIFY:
            case FINISHED:
            case KEY_UPDATE:
            case MESSAGE_HASH:
                ERROR("TLS handshake type not implemented: %d", type);
                sendError(conn, INTERNAL_ERROR);
                return;
            default:
                DEBUG("Unknown TLS handshake type: %d", type);
                sendError(conn, UNEXPECTED_MESSAGE);
                return;
        }
    } while (!readerEnd(&reader));
}

// TLS Records
static void decodeRecord(Connection* conn, Slice data) {
    if (data.length < 5) {
        WARN("TLS message is shorter than a complete header, waiting...");
        return;
    }

    Reader reader = readerFromSlice(data);
    Record record;
    record.type = readBE8(&reader);
    switch (record.type) {
        case ALERT:
        case APPLICATION_DATA:
        case CHANGE_CIPHER_SPEC:
        case HANDSHAKE:
            break;
        default:
            DEBUG("Unknown TLS content type: %d", record.type);
            sendError(conn, UNEXPECTED_MESSAGE);
            return;
    }

    record.legacy_version = readBE16(&reader);
    DEBUG("Record legacy version: %04X", record.legacy_version);

    record.length = readBE16(&reader);
    if (record.length > (2 << 14)) {
        DEBUG("TLS fragment length exceeds 2^14 bytes.");
        sendError(conn, RECORD_OVERFLOW);
        return;
    }
    if (record.length > readerRemaining(&reader)) {
        WARN("TLS message is shorter than fragment length, waiting...");
    }

    Slice fragment = readSlice(&reader, record.length);
    switch (record.type) {
        case HANDSHAKE:
            if (conn->status != START) {
                ERROR("Unexpected handshake message");
                sendError(conn, UNEXPECTED_MESSAGE);
                return;
            }
            decodeHandshake(conn, fragment);
            return;
        case CHANGE_CIPHER_SPEC:
            if ((conn->status != START && conn->status != WAIT) || fragment.length != 1 || fragment.start[0] != 1) {
                ERROR("Unexpected change cipher spec message");
                sendError(conn, UNEXPECTED_MESSAGE);
                return;
            }
            DEBUG("TLS Change Cipher Spec");
            return;
        case APPLICATION_DATA:
            if (conn->status == WAIT) {
                // todo: encrypted handshake messages
            } else if (conn->status == CONNECTED) {
                // todo: encrypted application data messages
            }
            ERROR("Unexpected application data message");
            sendError(conn, UNEXPECTED_MESSAGE);
            return;
        case ALERT:
            decodeAlert(conn, fragment);
            return;
        default:
            ERROR("TLS content type not implemented: %d", record.type);
            sendError(conn, INTERNAL_ERROR);
            return;
    }
}

// Events
static void onReceived(void* context, Slice data) {
    Connection* conn = context;

    if (conn->status == CLOSE) {
        return; // ingnore input.
    }

    decodeRecord(conn, data);
}

static void onSent(void* context) {
    Connection* conn = context;
    if (conn->status == CLOSE) {
        serverDisconnect(conn->server);
    }
}

static void onDisconnected(void* context) {
    Connection* conn = context;
    memoryRelease(conn->exchange_mem);
}

static ServerInbound onConnect(__attribute__((unused)) void* context, ServerOutbound server) {
    Connection* connection = allocate(server.mem, sizeof(Connection));
    connection->server = server;
    connection->exchange_mem = memoryNew(MiB(100));
    connection->status = START;

    return (ServerInbound) {
        .onReceived = onReceived,
        .onSent = onSent,
        .onDisconnected = onDisconnected,
        .context = connection
    };
}

bool tlsServer(Memory* mem, ServerInterface server) {
    return serverSetListener(server, onConnect, NULL);
}