#pragma once
// Merge rules, a port of Native/ModDrafts/UiMerge/tools/uimerge.py. Both must give the same bytes.
#include "phx.h"
#include <iterator>
#include <set>

namespace phx {
struct Conflict { size_t mod; const char* kind; std::string where; };

template<class F> void walk(Node& n, F&& f) {
    f(n);
    for (auto& s : n.slots) if (s) for (auto& o : s->objs) walk(*o, f);
}
template<size_t N> bool is(const Entry& e, const uint32_t (&hashes)[N]) { return std::ranges::find(hashes, e.f->hash) != std::end(hashes); }
template<size_t N> Entry* field(Node& n, const uint32_t (&hashes)[N]) {
    for (auto& s : n.slots) if (s && is(*s, hashes)) return &*s;
    return nullptr;
}
template<size_t N> Entry& need(Node& n, const uint32_t (&hashes)[N]) {
    if (auto* e = field(n, hashes)) return *e;
    throw Error("field missing");
}
inline void setList(Entry& e, std::vector<P> objs) {
    e.objs = std::move(objs);
    e.raw.clear(); e.head.clear(); e.gaps.clear();
    (e.objs.empty() ? e.raw : e.head) = leb(e.objs.size());
}
inline Bytes join(const std::vector<Bytes>& keys) {
    Bytes out;
    for (const auto& k : keys) out += pack(uint32_t(k.size())) + k;
    return out;
}
inline std::string hex(std::string_view b) {
    std::string out;
    for (const unsigned char c : b) { out += "0123456789abcdef"[c >> 4]; out += "0123456789abcdef"[c & 15]; }
    return out;
}
inline std::string guidText(std::string_view g) {
    Bytes b(g);
    if (b.size() != 16) return hex(b);
    std::reverse(b.begin(), b.begin() + 4); std::swap(b[4], b[5]); std::swap(b[6], b[7]);
    auto h = hex(b);
    for (const size_t i : {20, 16, 12, 8}) h.insert(i, "-");
    return h;
}
inline std::string fieldName(const Field& f) {
    const auto it = std::ranges::lower_bound(names, f.hash, {}, &Name::hash);
    return it != std::end(names) && it->hash == f.hash ? it->text : hex(pack(_byteswap_ulong(f.hash)));
}

// A file whose binding indices are replaced by the content they point to.
struct Doc {
    File file;
    std::vector<P> pool, sources;
    std::vector<Bytes> keys, sourceKeys;
    std::map<Bytes, uint32_t> at;

    explicit Doc(std::string_view data) : file(load(data)) {
        auto& root = *file.root;
        if (auto* e = field(root, Pool)) pool = e->objs;
        if (auto* e = field(root, Sources)) sources = e->objs;
        for (const auto& s : sources) sourceKeys.push_back(bytes(*s));
        std::map<Bytes, uint32_t> seen;
        for (const auto& o : pool) {
            const auto i = source(*o);
            auto k = join({bytes(need(*o, PropertyPath)), sourceKeys[i]});
            keys.push_back(k + pack(seen[k]++)); // the file may list an endpoint twice
            at[keys.back()] = uint32_t(keys.size() - 1);
        }
        walk(root, [&](Node& n) {
            for (auto& s : n.slots) {
                if (!s) continue;
                std::string_view raw = s->raw;
                if (is(*s, Source) || is(*s, Destination)) raw.remove_prefix(raw.size() - 4 * count(raw));
                else if (!is(*s, Track)) continue;
                for (size_t i = 0; i < raw.size(); i += 4) {
                    const auto k = unpack<uint32_t>(raw, i);
                    if (k >= keys.size()) throw Error("endpoint index out of range");
                    s->keys.push_back(keys[k]);
                }
                s->keyed = true;
                s->raw = join(s->keys);
            }
        });
    }
    uint32_t source(Node& endpoint) const {
        const auto i = unpack<uint32_t>(need(endpoint, SourceIndex).raw);
        if (i >= sources.size()) throw Error("source index out of range");
        return i;
    }
    uint32_t index(const Bytes& k, const std::vector<Doc>& others) {
        if (const auto it = at.find(k); it != at.end()) return it->second;
        const auto o = std::ranges::find_if(others, [&](const Doc& d) { return d.at.contains(k); });
        if (o == others.end()) throw Error("endpoint lost");
        auto n = std::make_shared<Node>(*o->pool[o->at.at(k)]);
        const auto i = o->source(*n);
        auto s = std::ranges::find(sourceKeys, o->sourceKeys[i]);
        if (s == sourceKeys.end()) {
            sourceKeys.push_back(o->sourceKeys[i]);
            sources.push_back(o->sources[i]);
            s = sourceKeys.end() - 1;
        }
        need(*n, SourceIndex).raw = pack(uint32_t(s - sourceKeys.begin()));
        pool.push_back(std::move(n));
        keys.push_back(k);
        return at[k] = uint32_t(keys.size() - 1);
    }
    // Turn the content back into indices. New endpoints are appended.
    Bytes finish(const std::vector<Doc>& others) {
        auto& root = *file.root;
        walk(root, [&](Node& n) {
            for (auto& s : n.slots) {
                if (!s || !s->keyed) continue;
                s->raw = is(*s, Track) ? Bytes() : leb(s->keys.size());
                for (const auto& k : s->keys) s->raw += pack(index(k, others));
                s->keys.clear();
                s->keyed = false;
            }
        });
        const auto store = [&](const auto& hashes, std::vector<P>& objs) {
            const auto fs = fieldsOf(*root.lay);
            const auto f = std::ranges::find_if(fs, [&](const Field& x) { return x.hash == hashes[0]; });
            if (f == fs.end()) { if (objs.empty()) return; throw Error("no endpoint list"); }
            auto& s = root.slots[size_t(f - fs.begin())];
            if (!s && !objs.empty()) { s.emplace(); s->f = &*f; }
            if (s) setList(*s, objs);
        };
        store(Pool, pool);
        store(Sources, sources);
        return save(file);
    }
};

struct Merger {
    size_t mod{};
    std::vector<Conflict>& report;
    void note(const char* kind, std::string where) { report.push_back({mod, kind, std::move(where)}); }

    static bool binder(Node& n) { return field(n, Destination) != nullptr; }
    static Entry* id(Node& n) { auto* e = field(n, UniqueId); return e ? e : field(n, PropertyIdPath); }
    static std::string nameOf(Node& n) {
        if (!n.guid.empty()) return guidText(n.guid);
        const auto* e = id(n);
        return e ? hex(e->raw) : binder(n) ? "binding" : hex(pack(_byteswap_ulong(n.type)));
    }
    // One key per element, false if the elements cannot be told apart.
    static bool keysOf(const std::vector<P>& objs, std::vector<Bytes>& out) {
        std::map<Bytes, uint32_t> seen;
        std::set<Bytes> all;
        for (const auto& o : objs) {
            Bytes k;
            const auto* e = id(*o);
            if (!o->guid.empty()) k = 'g' + o->guid;
            else if (binder(*o)) { k = 'b' + bytes(*o); const auto n = seen[k]++; k += pack(n); }
            else if (const auto* t = field(*o, Track)) k = 't' + pack(o->type) + t->raw;
            else if (e) k = 'i' + e->raw;
            else return false;
            if (!all.insert(k).second) return false;
            out.push_back(std::move(k));
        }
        return true;
    }
    static bool sameLayout(const Layout& a, const Layout& b) {
        return &a == &b || (a.count == b.count && std::ranges::equal(fieldsOf(a), fieldsOf(b), {}, &Field::hash, &Field::hash));
    }
    // Bring the changes from o to b into a. False: only the whole object can be replaced.
    bool object(Node& o, Node& a, Node& b, const std::string& path) {
        if (a.type != b.type || a.type != o.type || a.lay->count != o.lay->count || !sameLayout(*a.lay, *b.lay)) return false;
        for (size_t i = 0; i < a.slots.size(); ++i) {
            const auto& f = fields[a.lay->fieldAt + i];
            if (f.hash == Pool[0] || f.hash == Sources[0]) continue;
            static const Slot none;
            const auto& so = i < o.slots.size() ? o.slots[i] : none;
            auto &sa = a.slots[i], &sb = b.slots[i];
            if (same(sb, so) || same(sa, sb)) continue;
            if (same(sa, so)) { sa = sb; continue; }
            const auto where = path + '/' + fieldName(f);
            if (f.code == 0x4201 && std::ranges::find(Paths, f.hash) == std::end(Paths) && sa && sb && list(so, *sa, *sb, where)) continue;
            note("value", where);
            sa = sb;
        }
        return true;
    }
    bool list(const Slot& so, Entry& ea, Entry& eb, const std::string& path) {
        static const std::vector<P> none;
        const auto& oo = so ? so->objs : none;
        std::vector<Bytes> ko, ka, kb;
        if (!keysOf(oo, ko) || !keysOf(ea.objs, ka) || !keysOf(eb.objs, kb)) return false;
        std::map<Bytes, P> o, a, b;
        for (size_t i = 0; i < ko.size(); ++i) o[ko[i]] = oo[i];
        for (size_t i = 0; i < ka.size(); ++i) a[ka[i]] = ea.objs[i];
        for (size_t i = 0; i < kb.size(); ++i) b[kb[i]] = eb.objs[i];
        const auto wasInA = a;
        const auto equal = [](const P& x, const P& y) { return x == y || bytes(*x) == bytes(*y); };
        const auto where = [&](const P& n) { return path + '[' + nameOf(*n) + ']'; };
        auto res = ka;
        const auto common = [&](const std::vector<Bytes>& ks) {
            std::vector<Bytes> out;
            for (const auto& k : ks) if (o.contains(k) && wasInA.contains(k) && b.contains(k)) out.push_back(k);
            return out;
        };
        const auto co = common(ko), ca = common(ka), cb = common(kb);
        if (cb != co) { // the later mod sorted the elements anew
            if (ca != co && ca != cb) note("order", path);
            size_t next = 0;
            for (auto& k : res) if (o.contains(k) && b.contains(k)) k = cb[next++];
        }
        for (const auto& k : ko) {
            if (b.contains(k) || !a.contains(k)) continue;
            if (equal(a[k], o[k])) std::erase(res, k);
            else note("removed and changed", where(a[k]));
        }
        for (size_t i = 0; i < kb.size(); ++i) {
            const auto& k = kb[i];
            if (a.contains(k)) {
                if (!o.contains(k)) {
                    if (!equal(a[k], b[k])) { note("both added", where(b[k])); a[k] = b[k]; }
                } else if (!equal(b[k], o[k]) && !object(*o[k], *a[k], *b[k], where(b[k]))) {
                    if (!equal(a[k], o[k])) note("value", where(b[k]));
                    a[k] = b[k];
                }
                continue;
            }
            if (o.contains(k)) {
                if (equal(b[k], o[k])) continue;
                note("removed and changed", where(b[k]));
            }
            size_t at = 0;
            for (size_t j = i; j--;) {
                const auto p = std::ranges::find(res, kb[j]);
                if (p != res.end()) { at = size_t(p - res.begin()) + 1; break; }
            }
            while (at < res.size() && !o.contains(res[at]) && !b.contains(res[at])) ++at; // behind additions of earlier mods
            res.insert(res.begin() + ptrdiff_t(at), k);
            a[k] = b[k];
        }
        // Both replaced the same binding: the later one wins, otherwise two bindings would write one target.
        const auto targets = [](Node& n) { return need(n, Destination).keys; };
        std::set<Bytes> lost, again;
        for (const auto& k : ko) if (k[0] == 'b' && !wasInA.contains(k) && !b.contains(k)) for (auto& t : targets(*o[k])) lost.insert(t);
        for (const auto& k : kb) if (k[0] == 'b' && !o.contains(k)) for (auto& t : targets(*b[k])) if (lost.contains(t)) again.insert(t);
        for (const auto& k : ka) {
            if (k[0] != 'b' || o.contains(k) || b.contains(k)) continue;
            if (std::ranges::none_of(targets(*a[k]), [&](const Bytes& t) { return again.contains(t); })) continue;
            std::erase(res, k);
            note("value", path + "[binding]");
        }
        std::vector<P> objs;
        for (const auto& k : res) objs.push_back(a[k]);
        setList(ea, std::move(objs));
        return true;
    }

    // Bindings may point to elements and properties that another mod removed.
    using Names = std::set<Bytes>;
    struct Inventory { Names guids, properties; };
    static Inventory inventory(Node& root) {
        Inventory out;
        walk(root, [&](Node& n) { if (!n.guid.empty()) out.guids.insert(n.guid); });
        if (auto* e = field(root, CustomProperties)) for (auto& o : e->objs) out.properties.insert(need(*o, UniqueId).raw);
        return out;
    }
    struct Target { std::vector<Bytes> guids; Bytes property; };
    static std::map<Bytes, Target> targets(const std::vector<const Doc*>& docs) {
        std::map<Bytes, Target> out;
        for (const auto* d : docs) for (size_t i = 0; i < d->keys.size(); ++i) {
            const auto [it, added] = out.try_emplace(d->keys[i]);
            if (!added) continue;
            auto& t = it->second;
            for (auto& s : need(*d->sources[d->source(*d->pool[i])], SourcePath).objs)
                if (auto* r = field(*s, SourceObject); r && r->raw.size() == 21) t.guids.push_back(r->raw.substr(5));
            const auto& p = need(*d->pool[i], PropertyPath).objs;
            if (t.guids.empty() && !p.empty()) t.property = need(*p[0], UniqueId).raw;
        }
        return out;
    }
    static Names loose(Node& root, const Inventory& gone, const std::map<Bytes, Target>& to) {
        Names out;
        walk(root, [&](Node& n) {
            for (auto& s : n.slots) if (s && s->keyed) for (const auto& k : s->keys) {
                const auto& t = to.at(k);
                if (gone.properties.contains(t.property) || std::ranges::any_of(t.guids, [&](const Bytes& g) { return gone.guids.contains(g); })) out.insert(bytes(n));
            }
        });
        return out;
    }
    static Inventory minus(const Inventory& x, const Inventory& y) {
        Inventory out;
        std::ranges::set_difference(x.guids, y.guids, std::inserter(out.guids, out.guids.end()));
        std::ranges::set_difference(x.properties, y.properties, std::inserter(out.properties, out.properties.end()));
        return out;
    }
    // Bring the changes of the last mod b (against the original o) into a.
    void files(Doc& o, Doc& a, std::vector<Doc>& others) {
        auto& b = others.back();
        for (const auto& [t, v] : b.file.versions) if (a.file.versions.try_emplace(t, v).first->second != v) throw Error("different format versions");
        if (o.file.header != a.file.header || a.file.header != b.file.header || a.file.root->guid != b.file.root->guid) throw Error("different file headers");
        const auto ha = inventory(*a.file.root), hb = inventory(*b.file.root);
        auto all = inventory(*o.file.root);
        for (const auto* h : {&ha, &hb}) { all.guids.insert(h->guids.begin(), h->guids.end()); all.properties.insert(h->properties.begin(), h->properties.end()); }
        std::vector<const Doc*> docs{&o, &a}; // a already uses endpoints that only the files of the mods before b describe
        for (const auto& d : others) docs.push_back(&d);
        const auto to = targets(docs);
        auto before = loose(*a.file.root, minus(all, ha), to);
        before.merge(loose(*b.file.root, minus(all, hb), to));
        if (!object(*o.file.root, *a.file.root, *b.file.root, "")) throw Error("different root layouts");
        auto drop = loose(*a.file.root, minus(all, inventory(*a.file.root)), to);
        std::erase_if(drop, [&](const Bytes& x) { return before.contains(x); });
        if (drop.empty()) return;
        note("binding to removed element", std::to_string(drop.size()) + " dropped");
        walk(*a.file.root, [&](Node& n) {
            for (auto& s : n.slots) {
                if (!s || s->objs.empty()) continue;
                auto objs = s->objs;
                if (std::erase_if(objs, [&](const P& x) { return drop.contains(bytes(*x)); })) setList(*s, std::move(objs));
            }
        });
    }
};

// Merges the files of several mods in load order. mods must not be empty.
inline Bytes merge(std::string_view base, const std::vector<Bytes>& mods, std::vector<Conflict>& report) {
    std::vector<size_t> todo;
    for (size_t i = 0; i < mods.size(); ++i)
        if (mods[i] != base && std::ranges::none_of(todo, [&](size_t j) { return mods[j] == mods[i]; })) todo.push_back(i);
    if (todo.empty()) return mods.back();
    if (todo.size() == 1) return mods[todo[0]];
    Doc o(base), a(mods[todo[0]]);
    std::vector<Doc> others;
    for (size_t i = 1; i < todo.size(); ++i) {
        others.emplace_back(mods[todo[i]]);
        Merger{todo[i], report}.files(o, a, others);
    }
    return a.finish(others);
}
} // namespace phx
