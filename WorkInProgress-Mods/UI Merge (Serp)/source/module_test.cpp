// Loads the built module like the host does and plays mod loader passes with
// synthetic mod records: module_test MODULE.asi TEMP MODDRAFTS EXE...
// The process must lie in X/Bin/Win64 beside X/maindata, see out/mini.py.
#include "overlay.h"
#include "typed_hook.h"
#include <cstdio>
using namespace overlay;
static NmbDetour detour;
static NmbPolicy pass;
static std::string logText, hash;
static NmbHostInfo info{sizeof info, NMB_ABI_VERSION, "test", "test", nullptr, "test", 0, 0};
static int bad;
static void check(bool ok, const char* what) { printf("%s %s\n", ok ? "OK " : "BAD", what); bad += !ok; }
static void put(std::vector<std::byte>& o, size_t at, const auto& s) { memcpy(o.data() + at, &s, 32); }
static void list(const std::string& id, const std::wstring& root, bool zip = false) {
    std::vector<std::byte> o(0x200);
    const std::wstring sub = L"";
    put(o, 0x48, root); put(o, 0xD8, id); put(o, 0x1D0, sub);
    if (zip) o[0x68] = std::byte{1};
    NmbFrame f{};
    f.size = sizeof f; f.layout = detour.layout; f.pointers = detour.pointers;
    f.args[0] = reinterpret_cast<uintptr_t>(o.data()); f.args[1] = 1;
    detour.before(&f, detour.user);
}
static Bytes at(const fs::path& exe, uint32_t rva, size_t n) {
    std::ifstream f(exe, std::ios::binary);
    Bytes h(4096, '\0'); f.read(h.data(), 4096);
    const auto pe = phx::unpack<uint32_t>(h, 0x3c);
    const auto count = phx::unpack<uint16_t>(h, pe + 6), opt = phx::unpack<uint16_t>(h, pe + 20);
    for (unsigned i = 0; i < count; ++i) {
        const size_t s = pe + 24 + opt + 40 * i;
        const auto va = phx::unpack<uint32_t>(h, s + 12), raw = phx::unpack<uint32_t>(h, s + 16), ptr = phx::unpack<uint32_t>(h, s + 20);
        if (rva < va || rva >= va + raw) continue;
        Bytes out(n, '\0'); f.seekg(ptr + rva - va); f.read(out.data(), std::streamsize(n)); return out;
    }
    return {};
}
int wmain(int argc, wchar_t** argv) {
    if (argc < 5) return 2;
    NmbApi api{};
    api.size = sizeof api; api.version = NMB_ABI_VERSION;
    api.host_info = +[]() -> const NmbHostInfo* { return &info; };
    api.log = +[](const char* t) { logText += t; };
    api.begin_group = +[](const char*) -> uint64_t { return 1; };
    api.submit_group = +[](int ok) { return ok; };
    api.subscribe = +[](const char*, NmbPolicy p, void*) { pass = p; return 1; };
    api.add_detour = +[](const NmbDetour* d) { detour = *d; return 1; };
    fs::create_directories(argv[2]);
    SetEnvironmentVariableW(L"TMP", argv[2]);
    const auto dll = LoadLibraryW(argv[1]);
    const auto describe = dll ? reinterpret_cast<const NmbModule* (__cdecl*)()>(GetProcAddress(dll, "NativeModDescribe")) : nullptr;
    if (!describe) { printf("module not loadable\n"); return 1; }
    const auto* m = describe();
    info.executable_sha256 = "00";
    check(!m->init(&api) && !detour.size, "unknown game version refused");
    for (int i = 4; i < argc; ++i) {
        // Hashing both executables is the job of the host test, here the known names suffice.
        hash = i == 4 ? "b02b7b98761d6138093010b0e01c327c14f904822a4391d2c32a10e27e709535" : "c323fd6be31bef2cfd30a80cc6585818ba01e99799dc48e47862ab5a150da1e7";
        info.executable_sha256 = hash.c_str();
        check(m->init(&api) && at(argv[i], detour.rva, detour.length) == Bytes(reinterpret_cast<const char*>(detour.bytes), detour.length), i == 4 ? "entry bytes Ubisoft" : "entry bytes Steam");
    }
    const fs::path temp = argv[2], own = temp / L"zz UI Merge ä", a = temp / L"mod a", b = temp / L"mod b", scroll = fs::path(argv[3]) / L"ScrollableBuildTabs" / L"Scrollable Construction Tabs (Serp)";
    const std::string bar = "eff2372a-9b6d-44c8-8b18-fb143d7f338f", fresh = "11111111-2222-4333-8444-555555555555";
    fs::remove_all(temp);
    fs::create_directories(temp);
    for (const auto& d : {own, a, b}) fs::create_directories(d / Folder);
    const auto original = rda::extract(fs::path(argv[4]).parent_path().parent_path().parent_path() / L"maindata", {Prefix + bar}).at(Prefix + bar);
    // Mod a moves the first element of the construction bar.
    phx::Doc d(original);
    auto& widget = *phx::field(*d.file.root, {0xb2be2415u})->objs[0];
    phx::Entry* position = nullptr;
    for (auto& s : widget.slots) if (s && phx::fieldName(*s->f) == "Position") position = &*s;
    position->raw = phx::pack(1.f) + phx::pack(2.f) + phx::pack(3.f);
    const auto moved = d.finish({});
    store(a / Folder / bar, moved);
    store(a / Folder / fresh, "x"); store(b / Folder / fresh, "y");
    const auto merged = [&] { return own / Folder / bar; };
    const auto play = [&](bool withA, bool late = false) {
        logText.clear(); pass(nullptr, nullptr);
        if (withA) list("Mod_A", a.native());
        list("Scroll", scroll.native()); list("Mod_B", b.native()); list("Zipped", L"C:\\none.zip", true);
        list("zz_UI_Merge_Serp", own.native());
        if (late) list("zzz_late", a.native());
    };
    play(true);
    std::vector<phx::Conflict> none;
    const auto want = phx::merge(original, {moved, slurp(scroll / Folder / bar)}, none);
    check(fs::exists(merged()) && slurp(merged()) == want && none.empty(), "two mods merged into the own folder");
    check(want != moved && want.size() > slurp(scroll / Folder / bar).size() - 200, "both changes present");
    check(!fs::exists(own / Folder / fresh) && logText.find("no original") != Bytes::npos, "same new file in two mods is reported, not merged");
    check(logText.find("Zipped is a ZIP") != Bytes::npos, "ZIP mod reported");
    printf("%s", logText.c_str());
    const auto time = fs::last_write_time(merged());
    const auto start = GetTickCount64();
    play(true);
    check(fs::last_write_time(merged()) == time && logText.find("kept") != Bytes::npos, "unchanged mods: files kept");
    printf("repeat %llu ms\n", GetTickCount64() - start);
    store(merged(), "damaged");
    play(true);
    check(slurp(merged()) == want, "damaged result repaired");
    play(true, true);
    check(logText.find("zzz_late loads after UI Merge and replaces") != Bytes::npos, "later mod reported");
    play(false);
    check(!fs::exists(merged()), "one mod left: merged file removed");
    store(a / Folder / bar, "PHXWI broken");
    play(true);
    check(!fs::exists(merged()) && logText.find("not merged (") != Bytes::npos, "damaged mod file: nothing published");
    // Both mods move the same element.
    phx::Doc d2(original);
    for (auto& s : phx::field(*d2.file.root, {0xb2be2415u})->objs[0]->slots) if (s && phx::fieldName(*s->f) == "Position") s->raw = phx::pack(4.f) + phx::pack(5.f) + phx::pack(6.f);
    store(a / Folder / bar, moved); store(b / Folder / bar, d2.finish({}));
    for (const char* what : {"conflict named in the log", "conflict repeated at the next start"}) {
        play(true);
        check(logText.find("serp.uimerge: conflict in " + bar) != Bytes::npos && logText.find("Mod_B applied last") != Bytes::npos, what);
    }
    printf("%s", logText.c_str());
    fs::remove(b / Folder / bar);
    std::vector<std::string> extra;
    for (const auto& f : fs::recursive_directory_iterator(own)) if (f.is_regular_file() && f.path().parent_path() != own / Folder) extra.push_back(utf8(f.path().native()));
    check(extra.empty(), "no log or report file in the mod folder");

    // Scenes are named by a word, both mods add their own object. Then copies that keep their GUIDs.
    const auto maindata = fs::path(argv[4]).parent_path().parent_path().parent_path() / L"maindata";
    const std::string scene = "pausemenuscene", page = "867c89f9-79d5-4175-993c-0842408ab613", copy = "22222222-2222-4333-8444-555555555555";
    const auto originals = rda::extract(maindata, {Prefix + scene, Prefix + page});
    const auto& pageData = originals.at(Prefix + page);
    const auto edited = [&](float x, bool first) {
        phx::Doc s(originals.at(Prefix + scene));
        std::vector<phx::Entry*> places;
        phx::walk(*s.file.root, [&](phx::Node& n) { for (auto& e : n.slots) if (e && phx::fieldName(*e->f) == "Position" && e->raw.size() == 12) places.push_back(&*e); });
        (first ? places.front() : places.back())->raw = phx::pack(x) + phx::pack(2.f) + phx::pack(3.f);
        return s.finish({});
    };
    for (const auto& m2 : {a, b}) { fs::remove_all(m2 / Folder); fs::create_directories(m2 / Folder); }
    store(a / Folder / scene, edited(11.f, true)); store(b / Folder / scene, edited(12.f, false));
    play(true);
    none.clear();
    const auto both = phx::merge(originals.at(Prefix + scene), {edited(11.f, true), edited(12.f, false)}, none);
    check(fs::exists(own / Folder / scene) && slurp(own / Folder / scene) == both && none.empty(), "scene with a word as name merged");
    check(logText.find("GUIDs") == Bytes::npos, "no warning for edited originals and the scroll mod");
    play(true);
    check(logText.find("kept") != Bytes::npos, "merged scene kept");
    fs::remove(b / Folder / scene);
    const auto warned = [&](const std::string& t) { return logText.find("WARNING, duplicate GUIDs: " + t) != Bytes::npos; };
    store(b / Folder / copy, pageData);
    play(true);
    check(warned(copy + " of Mod_B has 13 object GUIDs in common with " + page + " of the game"), "copy of an original reported");
    printf("%s", logText.c_str());
    play(true);
    check(warned(copy + " of Mod_B has 13"), "warning repeated at the next start");
    store(a / Folder / fresh, pageData);
    play(true);
    check(warned(copy + " of Mod_B has 13 object GUIDs in common with " + page) && warned(fresh + " of Mod_A has 13") && warned(fresh + " of Mod_A has 13 object GUIDs in common with " + copy + " of Mod_B"), "same copy in two mods reported");
    fs::remove(a / Folder / fresh); fs::remove(b / Folder / copy);
    store(b / Folder / page, pageData);
    play(true);
    check(logText.find("GUIDs") == Bytes::npos, "replaced original not reported");
    store(b / Folder / copy, "PHXWI broken");
    play(true);
    check(logText.find("GUIDs not checked, file not readable: " + copy + " of Mod_B") != Bytes::npos, "unreadable file named");
    fs::remove_all(temp);
    printf(bad ? "PROBLEMS\n" : "all good\n");
    return bad;
}
