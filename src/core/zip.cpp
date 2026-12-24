#include "core/zip.h"

#include <cstring>

namespace ly {

namespace {

struct Bits {
    const uint8_t* p;
    const uint8_t* end;
    uint32_t buf = 0;
    int n = 0;
    bool bad = false;
    uint32_t take(int want) {
        while (n < want) {
            if (p == end) {
                bad = true;
                return 0;
            }
            buf |= static_cast<uint32_t>(*p++) << n;
            n += 8;
        }
        uint32_t v = buf & ((1u << want) - 1);
        buf >>= want;
        n -= want;
        return v;
    }
};

struct Huff {
    uint16_t count[16] = {};
    uint16_t sym[288] = {};
    void build(const uint8_t* len, int n) {
        std::memset(count, 0, sizeof count);
        for (int i = 0; i < n; ++i) ++count[len[i]];
        count[0] = 0;
        uint16_t at[16] = {};
        for (int i = 1; i < 15; ++i) at[i + 1] = static_cast<uint16_t>(at[i] + count[i]);
        for (int i = 0; i < n; ++i)
            if (len[i]) sym[at[len[i]]++] = static_cast<uint16_t>(i);
    }
    int read(Bits& b) const {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16; ++l) {
            code |= static_cast<int>(b.take(1));
            if (b.bad) return -1;
            int c = count[l];
            if (code - c < first) return sym[index + (code - first)];
            index += c;
            first = (first + c) << 1;
            code <<= 1;
        }
        return -1;
    }
};

bool inflate(std::string_view in, std::string& out, size_t expect) {
    static const uint16_t LB[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t LE[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t DB[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t DE[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    static const uint8_t ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    Bits b{reinterpret_cast<const uint8_t*>(in.data()), reinterpret_cast<const uint8_t*>(in.data()) + in.size()};
    out.clear();
    out.reserve(expect);
    for (bool last = false; !last;) {
        last = b.take(1) != 0;
        uint32_t type = b.take(2);
        if (b.bad || type == 3) return false;
        if (type == 0) {
            b.buf = 0;
            b.n = 0;
            if (b.end - b.p < 4) return false;
            size_t len = b.p[0] | (b.p[1] << 8), inv = b.p[2] | (b.p[3] << 8);
            b.p += 4;
            if ((len ^ 0xffff) != inv || static_cast<size_t>(b.end - b.p) < len || out.size() + len > expect) return false;
            out.append(reinterpret_cast<const char*>(b.p), len);
            b.p += len;
            continue;
        }
        Huff lit, dist;
        uint8_t len[320] = {};
        if (type == 1) {
            for (int i = 0; i < 288; ++i) len[i] = static_cast<uint8_t>(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
            lit.build(len, 288);
            std::memset(len, 5, 30);
            dist.build(len, 30);
        } else {
            int nl = static_cast<int>(b.take(5)) + 257, nd = static_cast<int>(b.take(5)) + 1, nc = static_cast<int>(b.take(4)) + 4;
            if (b.bad || nl > 286 || nd > 30) return false;
            for (int i = 0; i < nc; ++i) len[ORDER[i]] = static_cast<uint8_t>(b.take(3));
            Huff codes;
            codes.build(len, 19);
            std::memset(len, 0, sizeof len);
            for (int i = 0; i < nl + nd;) {
                int s = codes.read(b);
                if (s < 0) return false;
                if (s < 16) {
                    len[i++] = static_cast<uint8_t>(s);
                    continue;
                }
                uint8_t v = 0;
                int rep;
                if (s == 16) {
                    if (!i) return false;
                    v = len[i - 1];
                    rep = 3 + static_cast<int>(b.take(2));
                } else rep = s == 17 ? 3 + static_cast<int>(b.take(3)) : 11 + static_cast<int>(b.take(7));
                if (b.bad || i + rep > nl + nd) return false;
                while (rep--) len[i++] = v;
            }
            lit.build(len, nl);
            dist.build(len + nl, nd);
        }
        for (;;) {
            int s = lit.read(b);
            if (s < 0) return false;
            if (s == 256) break;
            if (s < 256) {
                if (out.size() >= expect) return false;
                out.push_back(static_cast<char>(s));
                continue;
            }
            s -= 257;
            if (s >= 29) return false;
            size_t n = LB[s] + b.take(LE[s]);
            int ds = dist.read(b);
            if (ds < 0 || ds >= 30) return false;
            size_t back = DB[ds] + b.take(DE[ds]);
            if (b.bad || back > out.size() || out.size() + n > expect) return false;
            size_t from = out.size() - back;
            for (size_t i = 0; i < n; ++i) out.push_back(out[from + i]);
        }
    }
    return out.size() == expect;
}

uint32_t le(const uint8_t* p, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v |= static_cast<uint32_t>(p[i]) << (8 * i);
    return v;
}

}

bool zip_list(std::string_view zip, std::vector<ZipEntry>& out) {
    out.clear();
    auto* z = reinterpret_cast<const uint8_t*>(zip.data());
    const size_t n = zip.size();
    if (n < 22) return false;
    size_t e = n - 22;
    size_t stop = n > 22 + 65535 ? n - 22 - 65535 : 0;
    while (le(z + e, 4) != 0x06054b50) {
        if (e == stop) return false;
        --e;
    }
    size_t count = le(z + e + 10, 2), at = le(z + e + 16, 4);
    for (size_t i = 0; i < count; ++i) {
        if (at + 46 > n || le(z + at, 4) != 0x02014b50) return false;
        size_t name_n = le(z + at + 28, 2), skip = name_n + le(z + at + 30, 2) + le(z + at + 32, 2);
        if (at + 46 + skip > n) return false;
        ZipEntry f;
        f.name = std::string(zip.substr(at + 46, name_n));
        f.size = le(z + at + 24, 4);
        f.packed = le(z + at + 20, 4);
        f.head = le(z + at + 42, 4);
        f.method = static_cast<int>(le(z + at + 10, 2));
        f.readable = !(le(z + at + 8, 2) & 1) && (f.method == 0 || f.method == 8);
        out.push_back(std::move(f));
        at += 46 + skip;
    }
    return true;
}

bool zip_read(std::string_view zip, const ZipEntry& f, std::string& out) {
    auto* z = reinterpret_cast<const uint8_t*>(zip.data());
    const size_t n = zip.size();
    if (!f.readable || f.head + 30 > n || le(z + f.head, 4) != 0x04034b50) return false;
    size_t data = f.head + 30 + le(z + f.head + 26, 2) + le(z + f.head + 28, 2);
    if (data > n || f.packed > n - data) return false;
    std::string_view body = zip.substr(data, f.packed);
    if (f.method == 0) {
        out = std::string(body);
        return true;
    }
    if (f.size / 1100 > f.packed + 1) return false;
    return inflate(body, out, f.size);
}

}
