// tests/look/look_dump.cpp - the module's merge for the editor's test (tests/editor/test_look_model.py), as a game's `look`
// answers it: look_dump <moby class,...> <file>=<path> ... -- <file>=<path> ... (the level's layers, then every level's; the
// first of each the base). A line a file: "L <stack> <name> <exists>"; a line an entry: "E <stack> <name> <line> <live>
// <overridden> <into>\t<text>\t<value>"; "N <note>".
#include <rac/look/look.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    std::vector<int> on;
    for (char* q = argc > 1 ? argv[1] : nullptr; q != nullptr && *q != 0;) {
        on.push_back(static_cast<int>(std::strtol(q, &q, 10)));
        if (*q != 0) ++q;
    }
    std::vector<rac::look::File> files[2];
    int at = 0;
    for (int i = 2; i < argc; ++i) {
        if (std::strcmp(argv[i], "--") == 0) { at = 1; continue; }
        const std::string a = argv[i];
        const size_t eq = a.find('=');
        if (eq == std::string::npos) return 2;
        files[at].push_back({a.substr(0, eq), a.substr(eq + 1)});
    }
    rac::look::Look l;
    l.read(files[0], files[1]);
    l.apply_classes(on);
    for (int k = 0; k < 2; ++k)
        for (const auto& la : k == 0 ? l.level_layers() : l.classes_layers()) {
            const char* stack = k == 0 ? "level" : "classes";
            std::printf("L\t%s\t%s\t%d\n", stack, la.file.name.c_str(), la.exists ? 1 : 0);
            for (size_t n = 0; n < la.lines.size(); ++n) {
                const auto& ln = la.lines[n];
                if (std::holds_alternative<std::monostate>(ln.entry)) continue;
                std::printf("E\t%s\t%s\t%zu\t%d\t%d\t%d\t%s\t%s\n", stack, la.file.name.c_str(), n, ln.live ? 1 : 0, ln.overridden ? 1 : 0, ln.folded_into,
                            ln.text.c_str(), rac::look::format(ln.entry).c_str());
            }
        }
    for (const std::string& s : l.notes) std::printf("N\t%s\n", s.c_str());
    return 0;
}
