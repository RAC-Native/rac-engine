// rac/skin/skin.h: skins, the looks a game's characters wear, for all four games (docs/skins.md). A skin is a folder of a
// mod, skins/<id>/skin.json and its images; for each texture of the character it changes (named by the game's texture hash,
// as the texture packs name them) it gives either a picture (a player's own) or a recipe applied to the texture the player
// extracted from their own disc (what we ship: no picture of the game's in our repositories). A skin changes only the
// objects it is put on: player 2's hero and not player 1's.
//
// No game code here, no PNG or file format of the game's: the game decodes its images (LoadImage) and says which objects
// are whose hero and which texture hash a texture has. Cosmetic only: nothing here enters the simulation.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace rac::skin {

// RGBA, 8 bits a channel, R in the low byte, alpha 0..255 (the game converts to and from its own range)
struct Image {
    std::uint32_t w = 0, h = 0;
    std::vector<std::uint32_t> rgba;
    bool operator==(const Image&) const = default;
};
// The game's PNG reader: false (and `error`) when the file is not an image it reads
using LoadImage = std::function<bool(const std::filesystem::path& path, Image& out, std::string& error)>;

// One region's colour change, in hue / saturation / value. `colour` (0xRRGGBB): the region takes its hue and saturation,
// each texel keeping its own value (its shading), then `value` scales it. `matrix` instead: the region's colour as a linear
// function of the original's, three rows (red, green, blue) of four numbers, the red, green and blue factors and a constant
// in the range 0..1; hue, sat, value and colour are then not used
struct Recolour {
    int region = -1;               // the mask's region (its red channel); -1: every texel
    float hue = 0;                 // degrees added
    float sat = 1, value = 1;      // scales, clamped to 0..1 after
    std::optional<std::uint32_t> colour;
    std::optional<std::array<float, 12>> matrix = std::nullopt;
};
inline constexpr float kMatrixLimit = 16;  // the largest factor a recipe's matrix may hold, either sign
enum class Blend { Normal, Multiply, Screen, Overlay, Add };
struct Layer {
    std::string file;
    Blend blend = Blend::Normal;
    double opacity = 1;
    int region = -1; // all regions
};

// Use png or resize the original (nearest by default) and add diff. Recolour the
// result by mask before applying the legacy overlay and ordered layers.
// Diff, mask and layer images all use the final dimensions.
struct TextureRecipe {
    std::uint64_t texture = 0;     // the game's hash of the original texture
    std::uint32_t scale = 1;       // 1..8
    std::string png, diff, mask, overlay;  // files in the skin's folder; empty: none
    std::vector<Recolour> recolour;
    bool bilinear = false;
    std::vector<Layer> layers;
};
struct Skin {
    std::string id;                // its folder's name
    std::string name, author;
    std::string character = "hero";  // the game maps it to its models
    std::vector<std::string> games;  // empty or "*": any game
    int slot_default = 0;          // the player (1..) it goes to first when players have not chosen; 0: none
    std::vector<TextureRecipe> textures;
    std::filesystem::path dir;
    std::uint64_t stamp = 0;       // FNV-1a 64 of skin.json and the files it names, in order: the same skin on two machines
    std::optional<std::uint32_t> eyes;  // 0xRRGGBB at the brightest point of the pulse
    bool for_game(std::string_view game) const;
};

// skin.json (docs/skins.md "Files") into `out` (its id, dir and stamp left to the caller). False: `error` says why
bool parse_skin(std::string_view json, Skin& out, std::string& error);

// The images a recipe names, loaded (empty Image: not named)
struct RecipeImages {
    Image png, diff, mask, overlay;
    std::vector<Image> layers;
};
// The texture a recipe gives from the original. False: `error` (a diff or mask not the original's size, no original for a
// recipe that needs one)
bool apply(const TextureRecipe& recipe, const Image* original, const RecipeImages& files, Image& out, std::string& error);
// The diff that turns `original` into `painted` (same size): per channel painted - original + 128, mod 256. apply() of a
// recipe with it gives `painted` back exactly
bool make_diff(const Image& original, const Image& painted, Image& diff, std::string& error);
// `img` made `k` times larger, each texel repeated k x k (the recipes' scale)
Image upscale(const Image& img, std::uint32_t k);

// The skin the player's own, or "original": the game's own look. Empty: not chosen
inline constexpr std::string_view kOriginal = "original";
// Who wears what. `chosen`: one per player (empty: not chosen; kOriginal; a skin id). `available`: the skins of that
// character for this game, in the catalog's order, with their slot_default. Single player: an unchosen player wears the
// original. Multiplayer: an unchosen player gets the skin whose slot_default is their number if nobody chose it (every
// player's own first), else one at random among those nobody wears yet, else one at random; `seed` is the session's, so
// every machine assigns the same. A game may offer kOriginal itself (with a slot_default): the game's own look is then one
// of the looks handed out.
// Returns one id (or kOriginal) per player
struct Offer {
    std::string id;
    int slot_default = 0;
};
std::vector<std::string> assign(std::span<const std::string> chosen, std::span<const Offer> available, bool multiplayer,
                                std::uint64_t seed);

class Catalog {
public:
    // `game`: the skins of other games are skipped ("rac1", "rac2", "rac3", "dl")
    Catalog(std::string game, LoadImage load);

    // The skins under each root's skins/ (a mod's folder), the first root first: a skin id found twice keeps the first
    // (a mod of higher priority) and logs the other. Replaces what was scanned before. `log`: one line each, "[skins] ..."
    // Thread-safe with the readers below: a scan's list is a new one, and the lists before it are kept (a Skin& or a
    // skins() taken before a scan stays valid; a scan is rare: the start, the mod menu)
    void scan(std::span<const std::filesystem::path> roots, std::vector<std::string>& log);

    const std::vector<Skin>& skins() const { return *skins_.load(std::memory_order_acquire); }
    const Skin* find(std::string_view id) const;
    // The skins of a character for this game, as assign() takes them
    std::vector<Offer> offers(std::string_view character) const;

    // What a skin puts in place of a texture: null when the skin leaves it alone (or its recipe failed: logged once).
    // `original`: the game's texture (needed by recipes, not by a png). Made once per (skin, texture) and kept. Thread-safe
    std::shared_ptr<const Image> texture(const Skin& skin, std::uint64_t texture_hash, const Image* original);
    // Each made texture dropped (a level's textures changed)
    void forget_textures();
    std::vector<std::string> take_log();

private:
    std::string game_;
    LoadImage load_;
    std::vector<std::unique_ptr<const std::vector<Skin>>> lists_;  // every scan's list (under mutex_), the last one current
    std::atomic<const std::vector<Skin>*> skins_;                 // the current list
    std::mutex mutex_;
    std::map<std::pair<std::string, std::uint64_t>, std::shared_ptr<const Image>> made_;
    std::vector<std::string> log_;
};

// FNV-1a 64 over bytes, from `h` (the stamp's)
std::uint64_t fnv1a64(const void* data, std::size_t size, std::uint64_t h = 0xcbf29ce484222325ull);

}  // namespace rac::skin
