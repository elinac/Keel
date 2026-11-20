// ftp_cert.cpp - see ftp_cert.h.
#include "ftp_cert.h"

#include <windows.h>
#include <wincrypt.h>

#include <vector>

#pragma comment(lib, "crypt32.lib")

namespace pulse::net {
namespace {

struct CertContext {
    PCCERT_CONTEXT ptr = nullptr;
    ~CertContext() {
        if (ptr) CertFreeCertificateContext(ptr);
    }
};

} // namespace

std::string PublicKeyPinFromPem(std::string_view pem) {
    if (pem.empty()) return {};
    DWORD der_size = 0;
    if (!CryptStringToBinaryA(pem.data(), static_cast<DWORD>(pem.size()), CRYPT_STRING_BASE64_ANY, nullptr, &der_size,
                              nullptr, nullptr) ||
        der_size == 0)
        return {};
    std::vector<BYTE> der(der_size);
    if (!CryptStringToBinaryA(pem.data(), static_cast<DWORD>(pem.size()), CRYPT_STRING_BASE64_ANY, der.data(), &der_size,
                              nullptr, nullptr))
        return {};

    CertContext cert;
    cert.ptr = CertCreateCertificateContext(X509_ASN_ENCODING | PKCS_7_ASN_ENCODING, der.data(), der_size);
    if (!cert.ptr) return {};

    DWORD spki_size = 0;
    if (!CryptEncodeObject(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, &cert.ptr->pCertInfo->SubjectPublicKeyInfo, nullptr,
                           &spki_size) ||
        spki_size == 0)
        return {};
    std::vector<BYTE> spki(spki_size);
    if (!CryptEncodeObject(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, &cert.ptr->pCertInfo->SubjectPublicKeyInfo,
                           spki.data(), &spki_size))
        return {};

    BYTE digest[32]{};
    DWORD digest_size = sizeof(digest);
    if (!CryptHashCertificate(0, CALG_SHA_256, 0, spki.data(), spki_size, digest, &digest_size) ||
        digest_size != sizeof(digest))
        return {};

    DWORD text_size = 0;
    if (!CryptBinaryToStringA(digest, sizeof(digest), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &text_size) ||
        text_size == 0)
        return {};
    std::string text(text_size, '\0');
    if (!CryptBinaryToStringA(digest, sizeof(digest), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, text.data(), &text_size))
        return {};
    text.resize(text_size);
    while (!text.empty() && text.back() == '\0') text.pop_back();
    return text;
}

} // namespace pulse::net
