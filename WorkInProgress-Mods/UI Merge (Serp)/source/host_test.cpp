// The real NativeModBase detour host installs the module's hook in a mapped,
// never started game image and calls it: host_test MODULE.asi TEMP EXE
// Behind the hook the image returns at once, so no game code runs.
#include "overlay.h"
#include "api.h"
#include "shared_host.h"
#include "tests/source_identity.h"
#include <MinHook.h>
#include <cstdio>
#include <cstdlib>
using namespace overlay;
#define CHECK(x) do { if (!(x)) { printf("BAD line %d: %s\n", __LINE__, #x); return 1; } } while (false)
static const std::vector<NmbCapability> caps{{sizeof(NmbCapability), NMB_ABI_VERSION, NMB_CAP_LOADER_PASS}};
static nmb::Policies policies(caps);
static nmb::SharedHost shared(policies);
static NmbHostInfo info{};
static std::string text;
int wmain(int argc, wchar_t** argv) {
    CHECK(argc == 4);
    const fs::path temp = argv[2], own = temp / L"own", a = temp / L"a", b = temp / L"b";
    fs::remove_all(temp);
    for (const auto& d : {own, a, b}) fs::create_directories(d / Folder);
    SetEnvironmentVariableW(L"TMP", argv[2]);
    const std::string name = "11111111-2222-4333-8444-555555555555";
    store(a / Folder / name, "x"); store(b / Folder / name, "y"); store(own / Folder / name, "old");
    const auto hash = nmb_test::Sha256(nmb_test::ReadAll(argv[3]));
    info.size = sizeof info; info.abi_version = NMB_ABI_VERSION; info.executable_sha256 = hash.c_str();
    const auto image = LoadLibraryExW(argv[3], nullptr, DONT_RESOLVE_DLL_REFERENCES);
    CHECK(image);
    auto* base = reinterpret_cast<unsigned char*>(image);
    const auto size = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew)->OptionalHeader.SizeOfImage;
    NmbApi api{};
    api.size = sizeof api; api.version = NMB_ABI_VERSION;
    api.host_info = +[]() -> const NmbHostInfo* { return &info; };
    api.log = +[](const char* t) { text += t; };
    api.begin_group = +[](const char* id) { return shared.begin(id); };
    api.submit_group = +[](int ok) -> int { return policies.submit_group(ok != 0); };
    api.subscribe = +[](const char* id, NmbPolicy p, void* user) -> int { return policies.subscribe(id, p, user); };
    api.add_detour = +[](const NmbDetour* d) -> int { return shared.add(d); };
    const auto dll = LoadLibraryW(argv[1]);
    CHECK(dll);
    const auto* module = reinterpret_cast<const NmbModule* (__cdecl*)()>(GetProcAddress(dll, "NativeModDescribe"))();
    CHECK(policies.begin(module->id) && policies.finish(module->init(&api) != 0));
    nmb::HookRegistry hooks;
    auto& engine = shared.detours;
    engine.validate(base, size, hash.c_str(), hooks);
    shared.describe();
    CHECK(engine.require(hooks) && hooks.hooks().size() == 1);
    for (const auto& g : policies.groups()) { if (!g->valid()) printf("%s\n", g->reason.c_str()); CHECK(g->valid()); }
    CHECK(MH_Initialize() == MH_OK);
    CHECK(hooks.create_all([](const nmb::HookSpec& s) { return MH_CreateHook(s.target, s.detour, s.original) == MH_OK && MH_QueueEnableHook(s.target) == MH_OK; }));
    CHECK(engine.verify() && MH_ApplyQueued() == MH_OK);
    policies.publish(); engine.publish(); shared.publish(true);
    auto* target = base + 0xb9e30;
    DWORD old{};
    CHECK(VirtualProtect(target + 5, 1, PAGE_EXECUTE_READWRITE, &old)); // the hook replaced only the first five bytes
    target[5] = 0xc3;
    const auto list = [&](const std::string& id, const fs::path& root) {
        std::vector<std::byte> o(0x200);
        const std::wstring path = root.parent_path().native(), sub = root.filename().native();
        memcpy(o.data() + 0x48, &path, 32); memcpy(o.data() + 0xD8, &id, 32); memcpy(o.data() + 0x1D0, &sub, 32);
        reinterpret_cast<void (*)(void*, void*)>(target)(o.data(), nullptr);
    };
    list("A", a); list("B", b); list("zz_UI_Merge_Serp", own);
    printf("%s", text.c_str());
    CHECK(text.find("no original") != Bytes::npos || text.find("no game archives") != Bytes::npos || text.find("failed") != Bytes::npos);
    CHECK(!fs::exists(own / Folder / name) && !fs::exists(own / L"UI-Merge.txt"));
    printf("OK host installs and calls the hook, %s\n", hash.substr(0, 8).c_str());
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), 0); // the mapped image must not be asked to clean up
}
