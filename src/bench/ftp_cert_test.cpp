// ftp_cert_test.cpp - public-key pin of a server certificate (ftp_cert.h).
#include "../net/ftp_cert.h"

#include <cstdio>
#include <string>

namespace {
int g_failures = 0;
int g_passes = 0;

void Check(bool ok, const char* what) {
    if (ok) {
        ++g_passes;
        std::printf("[PASS] %s\n", what);
    } else {
        ++g_failures;
        std::printf("[FAIL] %s\n", what);
    }
}

// Self-signed RSA-2048 test certificate (CN=pulse-ftp-test). The expected pin was computed
// independently: sha256 of the SubjectPublicKeyInfo DER, base64, parsed by a separate script.
const char kPem[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIDDjCCAfagAwIBAgIQFrMGaimYcLBPpDbgjw1GXzANBgkqhkiG9w0BAQsFADAZMRcwFQYDVQQD\n"
    "DA5wdWxzZS1mdHAtdGVzdDAgFw0yNjExMTgxMzQ4MjZaGA8yMDU2MTExODEzNTgyNlowGTEXMBUG\n"
    "A1UEAwwOcHVsc2UtZnRwLXRlc3QwggEiMA0GCSqGSIb3DQEBAQUAA4IBDwAwggEKAoIBAQDbsnA4\n"
    "k702oooTNq5MiubrrSOwkN/zLxbQbV7P/Zg4oM8ahlgve6Fb8qiiKEfyQ0uM0m5s/mW5sDrAHjS0\n"
    "vb1kFJDFYBNgMu+yrZVyDEo9as1Sq43J5ptZNm9C+l0DGhS2n+zQWEhclqglg6Oj1NsdZQTqzbmo\n"
    "nARyocPgx9D5NQMWeGaHOKBhK+1r7S2KwnG4kzkUcgrwMINBjl8JgbgrwDkYVNYB40guXys0AXHM\n"
    "JN/aQOVVSTGb84+tCjgM/dTjZBTsExDlYD/2xbDIYlCqmT1GnR0ubRZGLt4Ry9uUHNv8c6zdcLIx\n"
    "xAJngRMc15ZEoobBdEJWFnkTp5I2puGxAgMBAAGjUDBOMA4GA1UdDwEB/wQEAwIFoDAdBgNVHSUE\n"
    "FjAUBggrBgEFBQcDAgYIKwYBBQUHAwEwHQYDVR0OBBYEFK7zVwuXhkrgQd/bGJ31zQnX7GSDMA0G\n"
    "CSqGSIb3DQEBCwUAA4IBAQA9UujrtefVWFJrqIk052n9EXfxL9rZhaVJHHLZAsJQVimdj0xWnDvn\n"
    "0JPXDv6puaJTdyVAA4M2CzgjH3KTA4ewdTLVNZUqC+Bx9/++6zPPuMHFTfTuhxWIWTf4wSkSu4uZ\n"
    "UqcswEiuhkw3zAHD1nW2qa2S2TMhA+XTpsegnRCwsmHt7sdMw99UHVcX+ufYGBJeCEamj7iCHfRc\n"
    "itpUxr9fLY63umoKMVYoT5zVS9K/3qKn4KyzEUKcKqrdMVYmMnXz2sr82hmIXfprP8XJtnG8Ta8T\n"
    "rJlHx3WLRHvFTQE54RAIzVWL4BUd8QqNIf1C71nm3rU3SVaacAX8wGstnh7W\n"
    "-----END CERTIFICATE-----\n";
const char kExpectedPin[] = "Ttq+mHstV37DHdsBJOna1Eh+qCCWeIdDthcPBc/N+88=";
} // namespace

int main() {
    Check(pulse::net::PublicKeyPinFromPem(kPem) == kExpectedPin, "pin matches an independent SPKI SHA-256");
    Check(pulse::net::PublicKeyPinFromPem(kPem).size() == 44, "pin is 44 base64 characters");
    Check(pulse::net::PublicKeyPinFromPem("").empty(), "empty text has no pin");
    Check(pulse::net::PublicKeyPinFromPem("not a certificate").empty(), "garbage has no pin");
    Check(pulse::net::PublicKeyPinFromPem(
              "-----BEGIN CERTIFICATE-----\nAAAA\n-----END CERTIFICATE-----\n").empty(),
          "a block that is not an X.509 certificate has no pin");
    std::printf("pulse_ftp_cert_test: %d passed, %d failed\n", g_passes, g_failures);
    return g_failures == 0 ? 0 : 1;
}
