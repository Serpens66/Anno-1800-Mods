#pragma once
// Reads and writes Phoenix UI files (PHX..). Same rules as phoenixread.py and
// phoenixwrite.py of anno-toolbox. A layout missing from phoenix_table.h is an error.
#include "phoenix_table.h"
#include <algorithm>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace phx {
using Bytes = std::string;
struct Error : std::runtime_error { using runtime_error::runtime_error; };

template<class T> Bytes pack(T v) { return Bytes(reinterpret_cast<const char*>(&v), sizeof v); }
template<class T> T unpack(std::string_view b, size_t at = 0) {
    T v{};
    if (at > b.size() || b.size() - at < sizeof v) throw Error("value cut off");
    memcpy(&v, b.data() + at, sizeof v);
    return v;
}
inline Bytes leb(uint64_t v) {
    Bytes out;
    do { out += char((v & 127) | (v > 127 ? 128 : 0)); v >>= 7; } while (v);
    return out;
}

struct Node;
using P = std::shared_ptr<Node>;
struct Entry {
    const Field* f{};
    Bytes raw, head;               // raw without objects, otherwise head and gaps around them
    std::vector<P> objs;
    std::vector<Bytes> gaps;       // one per object or empty
    std::vector<uint16_t> codes;   // typed value lists only
    std::vector<Bytes> keys;       // contents behind binding indices, see merge.h
    bool keyed{};
};
using Slot = std::optional<Entry>;
struct Node {
    int flags = -1;                // -1: the root object
    Bytes guid;
    uint32_t type{};
    const Layout* lay{};
    std::vector<Slot> slots;       // one per layout field
};

inline std::span<const Field> fieldsOf(const Layout& l) { return {fields + l.fieldAt, l.fields}; }
inline std::span<const Record> recordsOf(const Layout& l) { return {records + l.recordAt, l.records}; }

inline void encode(const Node& n, Bytes& out);
inline void encode(const Entry& e, Bytes& out) {
    if (e.objs.empty()) { out += e.raw; return; }
    out += e.head;
    for (size_t i = 0; i < e.objs.size(); ++i) {
        encode(*e.objs[i], out);
        if (i < e.gaps.size()) out += e.gaps[i];
    }
}
inline void encode(const Node& n, Bytes& out) {
    if (n.flags < 0) out += n.guid;
    else {
        out += '\2'; out += char(n.flags);
        if (n.flags & 2) out += n.guid;
    }
    out += pack(n.type) + leb(n.lay->count);
    Bytes mask((n.lay->count + 7) / 8, '\0');
    for (size_t i = 0; i < std::min<size_t>(n.lay->count, n.slots.size()); ++i) if (n.slots[i]) mask[i / 8] = char(uint8_t(mask[i / 8]) | 128 >> i % 8);
    out += mask;
    for (const auto& s : n.slots) if (s) encode(*s, out);
}
template<class T> Bytes bytes(const T& x) { Bytes out; encode(x, out); return out; }
inline Bytes bytes(const Slot& s) { return s ? bytes(*s) : Bytes(); }
inline bool same(const Slot& a, const Slot& b) { return a.has_value() == b.has_value() && bytes(a) == bytes(b); }

inline size_t sizeOfCode(unsigned c) {
    switch (c) {
    case 0x100: case 0x400: return 1;
    case 0x600: return 2;
    case 0x700: case 0x800: case 0xB00: return 4;
    case 0x900: case 0xA00: case 0x1100: case 0x1A00: return 8;
    case 0x1200: return 12;
    case 0x1300: case 0x1900: return 16;
    default: return 0;
    }
}

struct File {
    Bytes header;                       // the 16 fixed bytes
    std::map<uint32_t, Bytes> versions; // type -> layout version
    std::vector<uint8_t> kinds;         // order of the totals, differs between editor versions
    P root;
};

class Reader {
    std::string_view d;
    size_t at{};
    unsigned depth{};
    File& file;
public:
    Reader(std::string_view data, File& out) : d(data), file(out) {}
    std::string_view take(size_t n) {
        if (n > d.size() - at) throw Error("file cut off");
        at += n;
        return d.substr(at - n, n);
    }
    template<class T> T num() { return unpack<T>(take(sizeof(T))); }
    size_t varint() {
        uint64_t v = 0;
        for (unsigned shift = 0; shift < 35; shift += 7) {
            const auto b = uint8_t(take(1)[0]);
            v |= uint64_t(b & 127) << shift;
            if (b < 128) return size_t(v);
        }
        throw Error("number too long");
    }
    void read() {
        file.header = take(16);
        if (!file.header.starts_with("PHX")) throw Error("not a Phoenix file");
        for (size_t n = varint(); n--;) {
            const auto type = num<uint32_t>();
            file.versions[type] = take(16);
            varint();
        }
        for (size_t n = varint(); n--;) { file.kinds.push_back(uint8_t(take(1)[0])); varint(); }
        varint();
        for (size_t n = varint(), i = (varint(), 0); i < n; ++i) if (take(1)[0] == 0x40) { varint(); varint(); } else varint();
        if (take(1)[0] != 2) throw Error("unexpected header");
        file.root = std::make_shared<Node>();
        file.root->guid = take(16);
        file.root->type = num<uint32_t>();
        body(*file.root);
        if (at != d.size()) throw Error("data left over");
    }
private:
    const Layout* layout(uint32_t type, size_t count) {
        auto it = std::ranges::lower_bound(layouts, type, {}, &Layout::type);
        for (; it != std::end(layouts) && it->type == type; ++it) {
            if (it->count == count && std::ranges::all_of(recordsOf(*it), [&](const Record& r) {
                    const auto v = file.versions.find(r.type);
                    return v != file.versions.end() && !memcmp(v->second.data(), r.guid, 16); })) return it;
        }
        throw Error("unknown file format version");
    }
    void body(Node& n) {
        if (++depth > 100) throw Error("nested too deeply");
        const size_t count = varint();
        n.lay = layout(n.type, count);
        const auto mask = take((count + 7) / 8);
        n.slots.resize(n.lay->fields);
        // Two video types count a field that the schema lacks. It is always absent.
        for (size_t i = n.slots.size(); i < count; ++i) if (uint8_t(mask[i / 8]) >> (7 - i % 8) & 1) throw Error("unknown field");
        for (size_t i = 0; i < n.slots.size(); ++i) {
            if (i < count && !(uint8_t(mask[i / 8]) >> (7 - i % 8) & 1)) continue;
            Entry e;
            e.f = &fields[n.lay->fieldAt + i];
            const size_t start = at;
            std::vector<std::pair<size_t, size_t>> parts;
            value(e.f->code, e, parts);
            if (parts.empty()) e.raw = d.substr(start, at - start);
            else {
                e.head = d.substr(start, parts[0].first - start);
                bool any = false;
                for (size_t k = 0; k < parts.size(); ++k) {
                    const size_t to = k + 1 < parts.size() ? parts[k + 1].first : at;
                    e.gaps.emplace_back(d.substr(parts[k].second, to - parts[k].second));
                    any |= !e.gaps.back().empty();
                }
                if (!any) e.gaps.clear();
            }
            n.slots[i] = std::move(e);
        }
        --depth;
    }
    void object(Entry& e, std::vector<std::pair<size_t, size_t>>& parts) {
        const size_t start = at;
        if (take(1)[0] != 2) throw Error("object expected");
        auto n = std::make_shared<Node>();
        n->flags = uint8_t(take(1)[0]);
        if (n->flags & 2) n->guid = take(16);
        n->type = num<uint32_t>();
        body(*n);
        e.objs.push_back(std::move(n));
        parts.emplace_back(start, at);
    }
    void boxed(unsigned code, Entry& e, std::vector<std::pair<size_t, size_t>>& parts) {
        if (code == 0x4000 || code == 0x4200) { take(4); object(e, parts); }
        else value(code, e, parts);
    }
    void value(unsigned code, Entry& e, std::vector<std::pair<size_t, size_t>>& parts) {
        if (!code) return;
        if (const auto n = sizeOfCode(code)) {
            if (code == 0x100 && uint8_t(d.at(at)) > 1) throw Error("implausible value");
            take(n);
            return;
        }
        if (code & 1) if (const auto n = sizeOfCode(code - 1)) { take(varint() * n); return; }
        switch (code) {
        case 0x1700: if (const auto n = varint()) take(n + 1); return;
        case 0x1F01:
            for (size_t n = varint(); n--;) {
                take(4);
                const auto inner = num<uint16_t>();
                e.codes.push_back(inner);
                if (inner == 0x4000 || inner == 0x4200) { take(8); object(e, parts); }
                else { take(4); boxed(inner, e, parts); }
            }
            return;
        case 0x1F00: boxed(num<uint16_t>(), e, parts); return;
        case 0x4300: case 0x4400: if (take(1)[0]) take(20); return;
        case 0x1000: take(4); return;
        case 0x4401: case 0x4100: take(varint() * 20); return;
        case 0x4200: if (!d.at(at)) { take(1); return; } object(e, parts); return;
        case 0x4201: for (size_t n = varint(); n--;) object(e, parts); return;
        case 0x4000: object(e, parts); return;
        default: throw Error("unknown value type");
        }
    }
};
inline File load(std::string_view data) {
    File f;
    try { Reader(data, f).read(); } catch (const std::out_of_range&) { throw Error("file cut off"); }
    return f;
}

inline size_t count(std::string_view raw) {
    size_t v = 0;
    for (size_t i = 0; i < raw.size() && i < 5; ++i) { v |= size_t(raw[i] & 127) << 7 * i; if (!(raw[i] & 128)) break; }
    return v;
}
class Writer {
    const File& file;
    std::vector<uint32_t> types;
    struct Token { uint8_t kind; size_t a, b; };
    std::vector<Token> tokens;
    size_t typeIndex(uint32_t t) const { return size_t(std::ranges::find(types, t) - types.begin()); }
    void add(uint32_t t) { if (std::ranges::find(types, t) == types.end()) types.push_back(t); }
    void order(const Node& n) {
        add(n.type);
        for (const auto& r : recordsOf(*n.lay)) {
            add(r.type);
            for (const auto& s : n.slots) if (s && s->f->record == r.type) for (const auto& o : s->objs) order(*o);
        }
    }
    void walk(const Node& n, bool token) {
        if (token) tokens.push_back({0x40, 1, typeIndex(n.type)});
        std::vector<Token> late;
        for (const auto& s : n.slots) {
            if (!s) continue;
            const unsigned code = s->f->code;
            if (code == 0x1F01) {
                if (!s->codes.empty()) tokens.push_back({0, s->codes.size(), 0});
                size_t next = 0;
                for (const auto c : s->codes)
                    if (c == 0x4000 || c == 0x4200) walk(*s->objs.at(next++), true);
                    else tokens.push_back({uint8_t(c >> 8), 1, 0});
            } else if (s->objs.empty()) {
                if (code & 1 && !s->raw.empty() && s->raw[0]) {
                    tokens.push_back({uint8_t(code >> 8), count(s->raw), 0});
                    if (s->f->late) late.push_back({0x51, count(s->raw), 0});
                }
            } else {
                if (code == 0x4201) tokens.push_back({0x42, s->objs.size(), 0});
                for (const auto& o : s->objs) walk(*o, code == 0x4200 || code == 0x4201);
            }
        }
        tokens.insert(tokens.end(), late.begin(), late.end());
    }
public:
    explicit Writer(const File& f) : file(f) {}
    Bytes write() {
        order(*file.root);
        walk(*file.root, true);
        std::vector<size_t> counts(types.size());
        std::map<uint8_t, size_t, std::greater<>> sums;
        Bytes body;
        for (const auto& t : tokens) {
            body += char(t.kind); body += leb(t.a);
            if (t.kind == 0x40) { ++counts[t.b]; body += leb(t.b); } else sums[t.kind] += t.a;
        }
        const auto zero = sums.find(0);
        const size_t untyped = zero == sums.end() ? 0 : zero->second;
        sums.erase(0);
        Bytes out = file.header + leb(types.size());
        for (size_t i = 0; i < types.size(); ++i) out += pack(types[i]) + file.versions.at(types[i]) + leb(counts[i]);
        std::vector<uint8_t> kinds;
        for (const auto& s : sums) kinds.push_back(s.first);
        if (std::ranges::is_permutation(kinds, file.kinds)) kinds = file.kinds;
        out += leb(kinds.size());
        for (const auto k : kinds) { out += char(k); out += leb(sums[k]); }
        out += leb(untyped) + leb(tokens.size()) + leb(body.size()) + body + '\2';
        encode(*file.root, out);
        return out;
    }
};
inline Bytes save(const File& f) { return Writer(f).write(); }
} // namespace phx
