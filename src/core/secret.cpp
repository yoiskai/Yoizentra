#include "core/secret.h"

#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>

#include <vector>

#include "core/base64.h"

#pragma comment(lib, "crypt32.lib")

namespace ly {

namespace {

constexpr std::string_view MARK = "dpapi:";

constexpr const char* UPDATE_KEY =
    "990920449762b00f66872d594d6c84579e3bdbaf95488f022863d4977dc34942"
    "ceadfd1eed04b14c60012b06f93b64d052ec210e9d68a2a4f4d77cef0ee94399";

std::vector<BYTE> from_hex(std::string_view s) {
    auto val = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
    std::vector<BYTE> out;
    for (size_t i = 0; i + 1 < s.size(); i += 2) out.push_back(static_cast<BYTE>(val(s[i]) * 16 + val(s[i + 1])));
    return out;
}

bool sha256(std::string_view data, BYTE (&out)[32]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return false;
    bool ok = BCryptHash(alg, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())), static_cast<ULONG>(data.size()), out, 32) == 0;
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

}

bool is_protected(std::string_view s) { return s.substr(0, MARK.size()) == MARK; }

std::string protect(const std::string& plain) {
    if (plain.empty()) return "";
    DATA_BLOB in{static_cast<DWORD>(plain.size()), reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()))}, out{};
    if (!CryptProtectData(&in, L"Yoizentra", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    std::string r = std::string(MARK) + base64_encode(std::string_view(reinterpret_cast<char*>(out.pbData), out.cbData));
    LocalFree(out.pbData);
    return r;
}

std::string unprotect(const std::string& stored) {
    if (!is_protected(stored)) return stored;
    std::string raw = base64_decode(std::string_view(stored).substr(MARK.size()));
    DATA_BLOB in{static_cast<DWORD>(raw.size()), reinterpret_cast<BYTE*>(raw.data())}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    std::string r(reinterpret_cast<char*>(out.pbData), out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return r;
}

bool update_is_genuine(const std::string& version, std::string_view exe, const std::string& sig) {
    BYTE hash[32];
    std::string raw = base64_decode(sig);
    if (raw.size() != 64 || !sha256(exe, hash)) return false;
    std::string text = "Yoizentra " + version + " ";
    for (BYTE b : hash) text += {"0123456789abcdef"[b >> 4], "0123456789abcdef"[b & 15]};
    if (!sha256(text, hash)) return false;

    BCRYPT_ECCKEY_BLOB head{BCRYPT_ECDSA_PUBLIC_P256_MAGIC, 32};
    std::vector<BYTE> blob(reinterpret_cast<BYTE*>(&head), reinterpret_cast<BYTE*>(&head) + sizeof head), xy = from_hex(UPDATE_KEY);
    blob.insert(blob.end(), xy.begin(), xy.end());
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    bool ok = BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0 &&
              BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob.data(), static_cast<ULONG>(blob.size()), 0) == 0 &&
              BCryptVerifySignature(key, nullptr, hash, sizeof hash, reinterpret_cast<PUCHAR>(raw.data()), static_cast<ULONG>(raw.size()), 0) == 0;
    if (key) BCryptDestroyKey(key);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

}
