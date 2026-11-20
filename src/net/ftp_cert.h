// ftp_cert.h - Public-key pin of a server certificate (base64 SHA-256 of the
// SubjectPublicKeyInfo), the value CURLOPT_PINNEDPUBLICKEY takes as sha256//<value>.
#pragma once
#include <string>
#include <string_view>

namespace pulse::net {

// pem: one "-----BEGIN CERTIFICATE-----" block (CERTINFO "Cert:" text).
// Returns the base64 pin without the "sha256//" prefix, or empty when the text is not a certificate.
std::string PublicKeyPinFromPem(std::string_view pem);

} // namespace pulse::net
