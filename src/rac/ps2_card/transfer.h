// The saves of a game moved between memory cards: `<game> --save-list | --save-import | --save-export` (docs/ps2-card.md).
// A game's saves are its product directories on a card (`BASCUS-...`), moved whole and never looked into, so every game can have
// this without its save format known. No window, no sound, no emulated memory. Standard output holds only JSON lines (one object
// a line: the launcher reads them); a failure is one plain line on standard error and a non-zero status (2: a wrong command
// line).
// (R&C1 has commands of the same names of its own, which also turn each save into its `.r1s` files.)
#ifndef RAC_PS2_CARD_TRANSFER_H
#define RAC_PS2_CARD_TRANSFER_H

#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

namespace rac::ps2_card {

// One release of the game's disc. Its directories on a card are those whose name begins with `prefix`: the region's two
// letters ("BA", "BE", "BI") and the serial, e.g. "BASCUS-97353"
struct Release {
    std::string prefix;
    std::string serial;  // "SCUS-97353"
    std::string region;  // "ntsc-u", "pal", "ntsc-j"
    bool playable = false;  // the port reads this release's saves; the others are listed, never imported
};
struct TransferGame {
    std::string program;  // "rac3-native": the messages' and the help's
    std::vector<Release> releases;
    std::filesystem::path memcard;  // the port's card folder (`<memcard>/<product directory>/<file>`); need not exist yet
    // the endings of the files the port itself keeps beside the game's (".pc"): never put on another kind of card
    std::vector<std::string> own_endings = {};
    // the endings of the files the port keeps for a save beside its card, `<memcard>/../<directory>-<save><ending>` (the settings
    // kept with a save, ".pc"): an import puts them away with the saves replaced, since they are not the new ones'
    std::vector<std::string> beside_endings = {};
};

// Whether `arg` is one of the three commands (the program hands its arguments over to transfer_run then)
bool is_transfer_command(const std::string& arg);
// The command in `args` (the program's arguments without its name) run: its status, 0 on success
int transfer_run(const TransferGame& game, const std::vector<std::string>& args, std::ostream& out, std::ostream& err);
void transfer_usage(const TransferGame& game, std::ostream& out);

}  // namespace rac::ps2_card

#endif
