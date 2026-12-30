#pragma once
// Reads single files from the game's RDA archives (Resource File V2.2).
// Layout as documented by anno-toolbox, docs/formats/rda-format.md.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace rda {
namespace fs = std::filesystem;
struct Error : std::runtime_error { using runtime_error::runtime_error; };

// Deflate with the two byte zlib header. The checksum is not verified, the caller checks the size.
class Inflate {
    const std::string& in;
    size_t at = 2;
    uint32_t hold{}, bitsHeld{};
    std::string out;
    size_t limit;
    unsigned bits(unsigned n) {
        while (bitsHeld < n) {
            if (at >= in.size()) throw Error("compressed data cut off");
            hold |= uint32_t(uint8_t(in[at++])) << bitsHeld;
            bitsHeld += 8;
        }
        const unsigned v = hold & ((1u << n) - 1);
        hold >>= n; bitsHeld -= n;
        return v;
    }
    struct Code {
        std::array<uint16_t, 16> counts{};
        std::array<uint16_t, 288> symbols{};
        Code(const uint8_t* lengths, size_t n) {
            for (size_t i = 0; i < n; ++i) ++counts[lengths[i]];
            counts[0] = 0;
            std::array<uint16_t, 16> next{};
            for (size_t i = 1; i < 16; ++i) next[i] = uint16_t(next[i - 1] + counts[i - 1]);
            for (size_t i = 0; i < n; ++i) if (lengths[i]) symbols[next[lengths[i]]++] = uint16_t(i);
        }
    };
    unsigned symbol(const Code& c) {
        int code = 0, first = 0, index = 0;
        for (size_t len = 1; len < 16; ++len) {
            code |= int(bits(1));
            const int n = c.counts[len];
            if (code - n < first) return c.symbols[size_t(index + code - first)];
            index += n; first = (first + n) << 1; code <<= 1;
        }
        throw Error("invalid compressed data");
    }
    void codes(const Code& lit, const Code& dist) {
        static constexpr uint16_t lbase[]{3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
        static constexpr uint8_t lext[]{0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
        static constexpr uint16_t dbase[]{1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
        static constexpr uint8_t dext[]{0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
        for (;;) {
            unsigned s = symbol(lit);
            if (s < 256) out += char(s);
            else if (s == 256) return;
            else {
                if ((s -= 257) >= std::size(lbase)) throw Error("invalid compressed data");
                size_t n = lbase[s] + bits(lext[s]);
                const unsigned d = symbol(dist);
                if (d >= std::size(dbase)) throw Error("invalid compressed data");
                const size_t back = dbase[d] + bits(dext[d]);
                if (back > out.size()) throw Error("invalid compressed data");
                while (n--) out += out[out.size() - back];
            }
            if (out.size() > limit) throw Error("compressed data too large");
        }
    }
public:
    Inflate(const std::string& data, size_t size) : in(data), limit(size) { out.reserve(size + 300); }
    std::string run() {
        for (bool last = false; !last;) {
            last = bits(1);
            const unsigned kind = bits(2);
            if (kind == 0) {
                hold = bitsHeld = 0; // stored blocks start at a byte
                if (in.size() < at + 4) throw Error("compressed data cut off");
                const size_t n = uint8_t(in[at]) | size_t(uint8_t(in[at + 1])) << 8;
                at += 4;
                if (in.size() - at < n || out.size() + n > limit) throw Error("compressed data cut off");
                out.append(in, at, n); at += n;
            } else if (kind == 1) {
                uint8_t l[320];
                std::fill(l, l + 144, uint8_t(8)); std::fill(l + 144, l + 256, uint8_t(9));
                std::fill(l + 256, l + 280, uint8_t(7)); std::fill(l + 280, l + 288, uint8_t(8)); std::fill(l + 288, l + 320, uint8_t(5));
                codes({l, 288}, {l + 288, 30});
            } else if (kind == 2) {
                const size_t nl = bits(5) + 257, nd = bits(5) + 1, nc = bits(4) + 4;
                static constexpr uint8_t order[]{16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
                uint8_t l[320]{};
                if (nl > 286) throw Error("invalid compressed data");
                for (size_t i = 0; i < nc; ++i) l[order[i]] = uint8_t(bits(3));
                const Code lengths(l, 19);
                memset(l, 0, sizeof l);
                for (size_t i = 0; i < nl + nd;) {
                    const unsigned s = symbol(lengths);
                    if (s < 16) { l[i++] = uint8_t(s); continue; }
                    if (s == 16 && !i) throw Error("invalid compressed data");
                    const uint8_t v = s == 16 ? l[i - 1] : uint8_t(0);
                    size_t n = s == 16 ? 3 + bits(2) : s == 17 ? 3 + bits(3) : 11 + bits(7);
                    if (i + n > nl + nd) throw Error("invalid compressed data");
                    while (n--) l[i++] = v;
                }
                codes({l, nl}, {l + nl, nd});
            } else throw Error("invalid compressed data");
        }
        return std::move(out);
    }
};

inline void decrypt(std::string& data) {
    uint32_t state = 0x71C71C71;
    for (size_t i = 0; i + 1 < data.size(); i += 2) {
        state = state * 214013 + 2531011;
        data[i] = char(data[i] ^ char(state >> 16));
        data[i + 1] = char(data[i + 1] ^ char(state >> 24 & 0x7F));
    }
}
inline std::string decode(std::string data, uint32_t flags, size_t size) {
    if (flags & 2) decrypt(data);
    if (flags & 1) data = Inflate(data, size).run();
    if (data.size() != size) throw Error("unexpected size");
    return data;
}

class Archive {
    std::ifstream file;
    uint64_t length{};
    std::string read(uint64_t at, uint64_t n) {
        if (at > length || n > length - at || n > (256u << 20)) throw Error("archive cut off");
        std::string out(size_t(n), '\0');
        file.seekg(std::streamoff(at));
        file.read(out.data(), std::streamsize(n));
        if (!file) throw Error("archive unreadable");
        return out;
    }
    static uint64_t u64(const std::string& b, size_t at) { uint64_t v; memcpy(&v, b.data() + at, 8); return v; }
    static uint32_t u32(const std::string& b, size_t at) { uint32_t v; memcpy(&v, b.data() + at, 4); return v; }
public:
    explicit Archive(const fs::path& path) : file(path, std::ios::binary) {
        if (!file) throw Error("archive unreadable");
        length = fs::file_size(path);
        if (read(0, 18) != "Resource File V2.2") throw Error("unknown archive version");
    }
    // Moves every wanted file this archive has into found. With a folder: all its files without extension.
    void extract(std::set<std::string>& wanted, std::map<std::string, std::string>& found, const std::string& folder = {}) {
        struct Place { uint64_t at, stored, size; uint32_t flags; };
        std::map<std::string, Place> places;
        std::set<uint64_t> seen;
        for (uint64_t block = u64(read(784, 8), 0); block && block < length && seen.insert(block).second;) {
            const auto h = read(block, 32);
            const auto flags = u32(h, 0), count = u32(h, 4);
            const auto stored = u64(h, 8), size = u64(h, 16);
            const uint64_t tail = flags & 4 && count && !(flags & 8) ? 16 : 0; // resident blocks carry two sizes more
            if (count) {
                if (stored + tail > block) throw Error("archive damaged");
                const auto rows = decode(read(block - tail - stored, stored), flags & 3, size_t(size));
                if (rows.size() / 560 < count) throw Error("archive damaged");
                for (size_t i = 0; i < count; ++i) {
                    // Compare the first letters before converting, most files are not ours.
                    const char* row = rows.data() + i * 560;
                    if (memcmp(row, L"data/ui/", 16)) continue;
                    std::string name;
                    for (size_t k = 0; k < 520 && (row[k] || row[k + 1]); k += 2) name += row[k + 1] ? '?' : char(row[k]);
                    if (folder.empty() ? !wanted.contains(name) : !name.starts_with(folder) || name.find('.') != name.npos || found.contains(name)) continue;
                    if (flags & 8) places.erase(name);
                    else places[name] = {u64(rows, i * 560 + 520), u64(rows, i * 560 + 528), u64(rows, i * 560 + 536), flags};
                }
            }
            block = u64(h, 24);
        }
        for (const auto& [name, p] : places) {
            if (p.flags & 4) throw Error("file in a resident block"); // not used for UI files
            found[name] = decode(read(p.at, p.stored), p.flags & 3, size_t(p.size));
            wanted.erase(name);
        }
    }
};
// The archive with the highest number wins, like in the game.
inline std::map<std::string, std::string> extract(const fs::path& maindata, std::set<std::string> wanted, const std::string& folder = {}) {
    std::map<unsigned, fs::path, std::greater<>> archives;
    for (const auto& e : fs::directory_iterator(maindata)) {
        const auto name = e.path().filename().wstring();
        size_t end = 4;
        while (end < name.size() && iswdigit(name[end])) ++end;
        if (name.starts_with(L"data") && end > 4 && end < 9 && _wcsicmp(name.c_str() + end, L".rda") == 0) archives[unsigned(std::stoul(name.substr(4)))] = e.path();
    }
    if (archives.empty()) throw Error("no game archives found");
    std::map<std::string, std::string> found;
    for (const auto& a : archives) {
        if (wanted.empty() && folder.empty()) break;
        if (fs::file_size(a.second) > 792) Archive(a.second).extract(wanted, found, folder);
    }
    return found;
}
} // namespace rda
