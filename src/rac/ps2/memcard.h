// rac/ps2/memcard.h (group memcard): the host's stand-ins for libmc, Sony's memory card library. On the PS2 it sends each call to the
// IOP's mcserv (server 0x80000400) through SIF RPC, and sceMcSync reports it finished: *cmd the command (1 GetInfo, 2 Open, 3 Close,
// 4 Seek, 5 Read, 6 Write, 0xb Mkdir, 0xc ChDir, 0xd GetDir, 0xf Delete, 0x10 Format, 0x11 Unformat), *result the reply word. The
// host stands in at the calls: a command is done at once, its result there at the next sceMcSync; a call made while one is pending is
// refused (-200). A game's own libmc.h may go on declaring the same functions, each with the address it stands in for (what its
// generators read).
//
// The card: port 0, slot 0 is a virtual 8 MB PS2 card held in memory, optionally backed by a host directory (written through: each
// write, mkdir and delete reaches the directory at once; its files are the files the game's code wrote, nothing added). A file there
// that cannot be read is shown with its size and reads as empty; it is tried again when opened, and until it is read, writing or
// deleting it answers -5: the save on the host is never replaced from an empty one. A game's folder may be a link. No card
// inserted: every call on it answers -10 (sceMcResNoCard). Port 1 never has a card.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <rac/ps2/ns.h>

namespace RAC_PS2_NS {

// sceMcInit: 0.
int32_t mc_init();
// sceMcGetInfo(port, slot, &type, &free, &format): 0 accepted. Result: 0 the same card, -1 a
// card newly seen (the first call after it was inserted), -2 unformatted, -10 no card; type 2
// (PS2 card), free clusters (KB), format 1 / 0.
int32_t mc_get_info(int32_t port, int32_t slot, uint32_t type, uint32_t free, uint32_t format);
// sceMcOpen(port, slot, name, mode): mode 1 read, 2 write, 3 both, 0x200 create (an existing
// file is not truncated), 0x40 a directory (sceMcMkdir). Result: a descriptor (>= 0) or -2
// unformatted, -3 no room, -4 not found (or the directory exists), -5 denied, -7 too many open.
int32_t mc_open(int32_t port, int32_t slot, uint32_t name, int32_t mode);
int32_t mc_mkdir(int32_t port, int32_t slot, uint32_t name);
int32_t mc_close(int32_t fd);
// sceMcSeek(fd, offset, origin 0 start / 1 current / 2 end): the new position.
int32_t mc_seek(int32_t fd, int32_t offset, int32_t origin);
// sceMcRead / sceMcWrite(fd, EE buffer, size): the bytes moved.
int32_t mc_read(int32_t fd, uint32_t buf, int32_t size);
int32_t mc_write(int32_t fd, uint32_t buf, int32_t size);
// sceMcGetDir(port, slot, pattern, mode 0 first / 1 next, max, table of 64-byte entries): the
// entries written (+0 created, +8 modified (sceMcStDateTime), +0x10 size, +0x14 attributes,
// +0x20 the name). A directory's "." and ".." come first, as on a PS2 card (size 0), with
// RAC_KNOB_MEMCARD_DOTS (memcard.cpp).
int32_t mc_get_dir(int32_t port, int32_t slot, uint32_t name, int32_t mode, int32_t max, uint32_t table);
// sceMcChdir(port, slot, dir, &current or 0): 0, or -4 no such directory.
int32_t mc_chdir(int32_t port, int32_t slot, uint32_t dir, uint32_t cur);
int32_t mc_format(int32_t port, int32_t slot);
// sceMcDelete(port, slot, name): 0, -4 not found, -5 denied, -6 a directory not empty.
int32_t mc_delete(int32_t port, int32_t slot, uint32_t name);
int32_t mc_unformat(int32_t port, int32_t slot);
// sceMcSync(mode, &cmd, &result): 1 the command finished (*cmd, *result written), -1 none.
int32_t mc_sync(int32_t mode, uint32_t cmd, uint32_t result);

// The host's card: inserted backed by `dir` (created when missing; empty: in memory only), or
// removed. The default card directory: $<PREFIX>MEMCARD_DIR, else memcard in the
// platform's data_dir() ($XDG_DATA_HOME/<app>, ~/.local/share/<app>).
void mc_card_insert(const std::string& dir);
void mc_card_remove();
// Files shown on the inserted card in a folder `name` of their own, in memory only, as mc_card_show_folder's below: never written to
// the host, none of the card's room, only when the card has no folder of that name. True when shown.
bool mc_card_show_files(const std::string& name, const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files);
// A folder of another place shown on the inserted card as `name` (a folder at the card's root), read from `host_folder` and never
// written back there: the game's writes in it stay in memory, and it takes none of the card's room. Only when the card has no folder of that name (its own wins). A game
// that looks for another game's saves (RAC2 and RAC3 look for Ratchet & Clank 1's, its card folder BASCUS-97199RATCHET) finds
// rac1-native's. True when shown.
bool mc_card_show_folder(const std::string& host_folder, const std::string& name);
// The save data made again never replaces a save: with the first file of a game's folder missing, empty or cut short, the game says there
// is no save data and offers to make it, and a yes wrote the default save over every slot. On, a file with more than 8 bytes on a card
// backed by a folder that is opened to be made (mode 0x200 with 2) is left as it is: the game's writes are taken and go nowhere, and it
// finds the save there when it reads it. A file shorter than what the game then writes is no whole save: it is made again like a missing
// one, once a copy of it is in <card>-backup/<folder>-cut. What a file of whole length holds is not looked at. ONLY for a game that saves
// into a slot without 0x200 (rac1: 2 to save, 0x203 to make): one that saves with it would never save again. Off by default;
// <PREFIX>MEMCARD_KEEP=0 / 1 in its place, <PREFIX>MEMCARD_LOG=1 shows the modes.
void mc_card_keep_saves(bool on);
bool mc_card_present();
std::string mc_default_card_dir();
// testing: the stand-in's state cleared (no card, no command pending), or a command pending set
void mc_reset();
void mc_set_pending(bool on, int32_t cmd, int32_t result);
void mc_snapshot_take();     // the card and the pending command kept / put back
void mc_snapshot_restore();
void mc_set_trace(uint32_t ee_word);  // a hash of the calls (and the data written) kept in this EE word
void mc_card_put(const std::string& path, const std::vector<uint8_t>& data);  // "DIR/FILE"
std::vector<uint8_t> mc_card_get(const std::string& path);
// The host's own files on the card (the PC version's per-save settings next to the
// game's files, which stay as the game wrote them): "DIR/FILE" written (through to the backing
// directory) when the card is present and DIR exists, else false; read: false when absent.
bool mc_card_file_write(const std::string& path, const std::vector<uint8_t>& data);
bool mc_card_file_read(const std::string& path, std::vector<uint8_t>& out);
// The saves the game moves on the card, told as each one's file is closed (or deleted), on the game's thread: `path` the save on the
// card ("DIR/save0.bin"), `host` its file on the host. A save is a file save<N>.bin; `kLoaded` when the game has read past its
// first block (the pages that list the saves read no further), `kWritten` when every write in it was made. Not told: a folder shown
// from another place, a card in memory only. For what a game keeps beside its saves (rac/kept/kept.h). Empty: nobody told.
enum class SaveEvent { kLoaded, kWritten, kDeleted };
void mc_card_on_save(std::function<void(SaveEvent, const std::string& path, const std::filesystem::path& host)> told);

}  // namespace RAC_PS2_NS
