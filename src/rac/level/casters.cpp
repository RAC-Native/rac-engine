#include <rac/level/casters.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <span>

namespace rac::level {

namespace {
constexpr std::uint32_t kSolid = 0x78;  // (mesh_builder.cpp's: a texel this opaque hides all behind it)

// Mostly see-through: under a quarter of the texels that show are solid (a leaf's soft edges leave it well over that)
bool see_through(const formats::Texture& t) {
    if (t.mips.empty()) return false;
    std::array<bool, 256> shows{}, solid{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        const std::uint32_t alpha = formats::palette_colour(t, i) >> 24;  // (0x80: 1)
        shows[i] = alpha >= 0x08, solid[i] = alpha >= 0x78;
    }
    std::size_t seen = 0, whole = 0;
    for (const std::uint8_t i : t.mips[0]) seen += shows[i], whole += solid[i];
    return whole * 4 < seen;
}

// A shrub's mesh is a plane, and every place of its class lays it level
bool lies_flat(const LevelModel& m, const scene::WorldClass& c) {
    if (c.kind != scene::WorldKind::Shrub || c.instance_count == 0) return false;
    std::array<float, 3> low, high;
    low.fill(1e30f), high.fill(-1e30f);
    const scene::Mesh::Span& part = m.meshes[c.mesh].part[0];
    for (std::uint32_t r = part.first; r < part.first + part.count; ++r) {
        const scene::Range& range = m.mesh.ranges[r];
        for (std::uint32_t i = 0; i < range.index_count; ++i) {
            const scene::Vec3& p = m.mesh.vertices[m.mesh.indices[range.first_index + i] + static_cast<std::uint32_t>(range.vertex_base)].pos;
            const std::array<float, 3> at{p.x, p.y, p.z};
            for (std::size_t k = 0; k < 3; ++k) low[k] = std::min(low[k], at[k]), high[k] = std::max(high[k], at[k]);
        }
    }
    std::array<float, 3> size;
    for (std::size_t k = 0; k < 3; ++k) size[k] = high[k] - low[k];
    const auto thin = static_cast<std::size_t>(std::min_element(size.begin(), size.end()) - size.begin());
    if (!(size[thin] <= 0.02f * *std::max_element(size.begin(), size.end()))) return false;  // (an empty one too)
    for (std::uint32_t i = c.first_instance; i < c.first_instance + c.instance_count; ++i) {
        const scene::Placement& p = m.placements[i];
        const scene::Vec3& n = thin == 0 ? p.ax : thin == 1 ? p.ay : p.az;
        if (std::abs(n.z) < 0.9f * std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z)) return false;
    }
    return true;
}

}  // namespace

std::size_t leave_out_light(LevelModel& m, const Glows& glows) {
    using scene::WorldKind;
    std::map<std::pair<std::uint32_t, std::uint32_t>, bool> known;  // (by the texture's kind and number)
    const auto clear = [&](std::uint32_t array, std::uint32_t layer) {
        if (array >= m.mesh.arrays.size() || layer >= m.mesh.arrays[array].layers.size() || m.textures == nullptr) return false;
        const auto [kind, index] = m.mesh.arrays[array].layers[layer];
        if (kind >= m.textures->of.size() || index >= m.textures->of[kind].size()) return false;
        const auto [it, fresh] = known.insert({{kind, index}, false});
        if (fresh) it->second = see_through(m.textures->of[kind][index]);
        return it->second;
    };
    constexpr std::uint32_t kLayer = (1u << scene::kLayerBits) - 1, kColour = 0x7fffffff;  // (scene::moved_layer, scene::vertex_colour)
    std::size_t out = 0;
    for (std::uint32_t k = 0; k < m.classes.size(); ++k) {
        const scene::WorldClass& c = m.classes[k];
        const bool ground = c.kind == WorldKind::Terrain, flat = lies_flat(m, c);
        for (std::uint32_t mesh = c.mesh; mesh < c.mesh + (ground ? c.instance_count : 1); ++mesh)
            for (const scene::Mesh::Span& part : m.meshes[mesh].part)
                for (std::uint32_t r = part.first; r < part.first + part.count; ++r) {
                    scene::Range& range = m.mesh.ranges[r];
                    if (range.surface != scene::Surface::Cutout) continue;
                    const std::uint32_t array = m.mesh.textures[range.texture].array;
                    std::uint32_t* const from = m.mesh.indices.data() + range.first_index;
                    std::uint32_t kept = 0;
                    for (std::uint32_t i = 0; i + 2 < range.index_count; i += 3) {
                        const auto vertex = [&](std::uint32_t j) { return from[i + j] + static_cast<std::uint32_t>(range.vertex_base); };
                        bool light = flat;
                        if (!light) light = clear(array, (ground ? m.mesh.terrain[vertex(0)].layer : m.mesh.vertices[vertex(0)].layer) & kLayer);
                        if (!light && c.kind == WorldKind::Tie && glows) {
                            light = true;
                            for (std::uint32_t j = 0; j < 3 && light; ++j) light = glows(k, m.mesh.vertices[vertex(j)].colours & kColour);
                        }
                        if (light) ++out;
                        else std::copy_n(from + i, 3, from + kept), kept += 3;
                    }
                    range.index_count = kept;
                    if (kept == 0) range.surface = scene::Surface::Blend;  // (the maps pass over it)
                }
    }
    return out;
}

Merged merge_solid(LevelModel& m) {
    using scene::Range;
    using scene::Surface;
    constexpr std::uint32_t kLayer = (1u << scene::kLayerBits) - 1;
    auto& mesh = m.mesh;
    Merged done;

    // The ranges: a part's solid ones as one, then what is cut out, each as it was
    std::vector<std::uint32_t> indices;
    std::vector<Range> ranges;
    indices.reserve(mesh.indices.size());
    std::map<std::pair<std::uint32_t, std::uint32_t>, scene::Mesh::Span> moved;  // (details may share theirs)
    for (scene::Mesh& one : m.meshes)
        for (scene::Mesh::Span& part : one.part) {
            if (part.count == 0) continue;
            const auto [it, fresh] = moved.insert({{part.first, part.count}, {}});
            if (fresh) {
                const auto put = [&](const Range& from) {
                    for (std::uint32_t i = 0; i < from.index_count; ++i) indices.push_back(mesh.indices[from.first_index + i] + static_cast<std::uint32_t>(from.vertex_base));
                };
                const auto first = static_cast<std::uint32_t>(ranges.size());
                const std::span<const Range> old{mesh.ranges.data() + part.first, part.count};
                Range solid;
                solid.first_index = static_cast<std::uint32_t>(indices.size());
                for (const Range& r : old)
                    if (r.surface == Surface::Opaque) put(r), solid.texture = r.texture, ++done.before;
                solid.index_count = static_cast<std::uint32_t>(indices.size()) - solid.first_index;
                if (solid.index_count != 0) ranges.push_back(solid);
                for (const Range& r : old) {
                    if (r.surface != Surface::Cutout) continue;
                    Range cut = r;
                    cut.first_index = static_cast<std::uint32_t>(indices.size()), cut.vertex_base = 0;
                    put(r), ranges.push_back(cut), ++done.before;
                }
                it->second = {first, static_cast<std::uint32_t>(ranges.size()) - first};
            }
            part = it->second;
        }
    mesh.indices = std::move(indices), mesh.ranges = std::move(ranges);
    done.after = mesh.ranges.size();

    // The textures: the layers that something cut out reads. A vertex may be read with two arrays, by one number: then it is made twice
    std::set<std::uint32_t> ground;
    for (const scene::WorldClass& c : m.classes)
        if (c.kind == scene::WorldKind::Terrain)
            for (std::uint32_t k = c.mesh; k < c.mesh + c.instance_count; ++k)
                for (const auto& part : m.meshes[k].part)
                    for (std::uint32_t r = part.first; r < part.first + part.count; ++r) ground.insert(r);
    std::vector<std::map<std::uint32_t, std::uint32_t>> layers(mesh.arrays.size());  // (by array: the old number, the new one)
    const auto renumber = [&](auto& all, bool terrain) {
        constexpr std::uint32_t kNone = ~0u;
        const auto old = all;
        std::vector<std::uint32_t> owner(all.size(), kNone);
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> again;  // (by the vertex and its second array)
        for (std::uint32_t r = 0; r < mesh.ranges.size(); ++r) {
            const Range& range = mesh.ranges[r];
            if (range.surface != Surface::Cutout || ground.contains(r) != terrain) continue;
            const std::uint32_t array = mesh.textures[range.texture].array;
            for (std::uint32_t i = range.first_index; i < range.first_index + range.index_count; ++i) {
                std::uint32_t& v = mesh.indices[i];
                if (owner[v] == array) continue;
                auto vertex = old[v];
                vertex.layer = (vertex.layer & ~kLayer) | layers[array].insert({vertex.layer & kLayer, static_cast<std::uint32_t>(layers[array].size())}).first->second;
                if (owner[v] == kNone) {
                    owner[v] = array, all[v] = vertex;
                    continue;
                }
                const auto [it, fresh] = again.insert({{v, array}, static_cast<std::uint32_t>(all.size())});
                if (fresh) all.push_back(vertex);
                v = it->second;
            }
        }
    };
    renumber(mesh.vertices, false), renumber(mesh.terrain, true);
    for (std::size_t a = 0; a < mesh.arrays.size(); ++a) {
        auto& array = mesh.arrays[a];
        done.layers_before += array.layers.size();
        std::vector<MeshBuilder::Layer> left(layers[a].size());
        for (const auto& [was, is] : layers[a]) left[is] = array.layers[was];
        if (left.empty()) array.w = array.h = 8, left.push_back({kKinds, 0});  // (an array is never empty)
        else done.layers_after += left.size();
        array.layers = std::move(left);
    }
    return done;
}

ForMaps make_casting(GcLevel& level) {
    ForMaps done;
    auto m = std::make_shared<LevelModel>(*level.model);
    for (std::size_t i = m->mesh.moves ? std::size_t{16} * MeshBuilder::kMatrices : 0; i < m->colours.size(); ++i) m->colours[i] |= 0xa0000000u;
    m->shines.clear(), m->mesh.shine_vertices.clear(), m->mesh.shine_indices.clear(), m->mesh.shine_ranges.clear();
    done.light = leave_out_light(*m, [&](std::uint32_t cls, std::uint32_t colour) {
        const scene::WorldClass& c = m->classes[cls];
        if (c.instance_count == 0) return false;
        const formats::TieClass& tie = level.tie_class(level.tie_class_of(c.first_instance));
        constexpr std::uint16_t kSpecial = formats::kTieSpecialColour;
        if (tie.colours > kSpecial || colour >= tie.mixes.size()) return false;  // (one with that many has its own there)
        const auto& of = tie.mixes[colour].of;
        return std::all_of(of.begin(), of.end(), [](std::uint16_t i) { return i == kSpecial; });
    });
    done.merged = merge_solid(*m);
    level.model = std::move(m);
    return done;
}

std::shared_ptr<const MobyModels> casting_mobys(std::vector<MobySource> classes, std::vector<formats::Texture> textures, std::uint32_t alpha_test) {
    if (classes.empty() || textures.empty()) return nullptr;
    enum : std::uint8_t { Solid, Cut, Empty };
    std::vector<std::uint8_t> kinds(textures.size(), Solid), used(textures.size());
    for (std::size_t i = 0; i < textures.size(); ++i) {
        const formats::Texture& t = textures[i];
        if (t.mips.empty()) continue;
        std::array<std::uint32_t, 256> alpha;
        for (std::uint32_t k = 0; k < alpha.size(); ++k) alpha[k] = formats::palette_colour(t, k) >> 24;
        std::uint32_t least = 0xff, most = 0;
        for (const std::uint8_t k : t.mips[0]) least = std::min(least, alpha[k]), most = std::max(most, alpha[k]);
        kinds[i] = least >= kSolid ? Solid : most >= alpha_test ? Cut : Empty;
    }
    for (MobySource& s : classes)
        for (formats::MobyDetail& d : s.shape.details)
            std::erase_if(d.parts, [&](formats::MobyPart& p) {
                const std::size_t local = static_cast<std::size_t>(p.texture);
                const std::size_t own = p.texture >= 0 && local < s.textures.size() ? s.textures[local] : textures.size();
                const std::uint8_t kind = own < kinds.size() ? kinds[own] : std::uint8_t{Solid};
                if (kind == Solid) p.texture = -1, p.use = {};
                else used[own] = 1;
                return kind == Empty;
            });
    for (std::size_t i = 0; i < textures.size(); ++i)
        if (used[i] == 0 || kinds[i] != Cut) textures[i].mips.clear();
    auto own = std::make_shared<OwnTextures>();
    own->of[kMobys] = std::move(textures);
    return make_moby_models(classes, std::move(own));
}

void CastFrames::keep(CastFrame&& f) {
    const std::scoped_lock lock(mutex_);
    std::swap(by_[f.id % by_.size()], f);
}
void CastFrames::put(CastFrame f, WorldFrame world, GcLevel& level) {
    world.id = f.id;
    keep(std::move(f));
    worlds_.put(std::move(world), level);
}
void CastFrames::put(CastFrame f, WorldFrame world, ColourTable& colours) {
    world.id = f.id;
    keep(std::move(f));
    worlds_.put(std::move(world), colours);
}

bool CastFrames::take(std::uint32_t id, std::optional<WorldFrames::Taken>& world, CastFrame& out) {
    world = worlds_.take(id);
    const std::scoped_lock lock(mutex_);
    CastFrame& f = by_[id % by_.size()];
    if (world && world->frame.model != nullptr && f.id == id) std::swap(out, f);
    else world.reset();
    return world.has_value();
}

LevelCaster::LevelCaster(gpu::Device& device, gpu::ShaderId first, int slots, CastFrames& frames)
    : device_(device), frames_(frames), drawer_(device, scene::scene_shader_ids(first).world, slots),
      moby_drawer_(device, scene::scene_shader_ids(first).world, scene::scene_shader_ids(first).object, slots), cast_(scene::scene_shader_ids(first).cast),
      cover_(scene::scene_shader_ids(first).shadow + scene::kShadowCoverVert), slots_(slots) {}

LevelCaster::~LevelCaster() {
    frames_.wanted_ = false, frames_.ready_ = nullptr;
    forget_kept();
    if (!dropped_.empty()) device_.wait_idle();
    for (const Dropped& d : dropped_) device_.destroy(d.image);
}

void LevelCaster::forget_kept() {
    for (Kept& k : kept_) {
        if (k.image != nullptr) dropped_.push_back({k.image, slots_});
        k = {};
    }
}

bool LevelCaster::begin(const void* cmd, int slot, bool fresh, std::uint32_t id, std::string& why) {
    frames_.wanted_.store(true, std::memory_order_relaxed);
    if (fresh) std::erase_if(dropped_, [&](Dropped& d) { return --d.starts < 0 ? device_.destroy(d.image), true : false; });
    for (Kept& k : kept_) k.now.reset();
    still_ = 0;
    if (!frames_.take(id, now_, frame_)) return false;
    const auto& model = now_->frame.model;
    if (model != loaded_) owed_.clear();
    if (model != moves_of_) forget_kept(), moves_.assign(frame_.instances.size(), false), movers_ = 0, moves_of_ = model;
    for (const scene::Moved& m : now_->moved)
        if (m.instance < moves_.size() && !moves_[m.instance]) moves_[m.instance] = true, ++movers_;
    windy_ = frame_.wind.lean != 0.0f || frame_.wind.flutter != 0.0f;
    owed_.insert(owed_.end(), now_->moved.begin(), now_->moved.end());
    if (!fresh) {  // (the slot's buffers are being read: another level waits for the next)
        if (model != loaded_) now_.reset();
        return now_.has_value();
    }
    std::string error;
    device_.begin_external(cmd, slot, true);
    const bool good = drawer_.begin_frame(slot, model, {}, frame_.wind, error, owed_);
    mobys_.clear(), joints_.clear();
    if (good && frame_.moby_models != nullptr && !frame_.mobys.empty()) {
        std::string moby_error;
        mobys_.swap(frame_.mobys), joints_.swap(frame_.joints);
        if (!moby_drawer_.begin_frame(slot, frame_.moby_models, mobys_, joints_, moby_error)) mobys_.clear();
        if (!moby_error.empty()) why = "the mobys out of the view: " + moby_error;
    }
    device_.end_external();
    owed_.clear();
    if (!good) {
        if (!error.empty()) why = "the level: " + error;
        now_.reset(), loaded_.reset();
        frames_.ready_.store(nullptr, std::memory_order_release);
        return false;
    }
    loaded_ = model;
    frames_.ready_.store(model.get(), std::memory_order_release);
    return true;
}

template <class Renderer, class List>
void LevelCaster::cast(Renderer& renderer, const List& list, const scene::CastView& map) {
    const auto was = renderer.stats();
    renderer.cast(map, now_->frame.view, list, cast_);
    stats_.draws += renderer.stats().draws - was.draws, stats_.triangles += renderer.stats().triangles - was.triangles;
}

void LevelCaster::keep(const void* cmd, int slot, int k, const look::Cascade& c) {
    if (!now_ || k < 0 || k >= look::kCascades || !device_.caps().shadow_maps) return;
    if (still_ == 0) {
        std::uint64_t h = 14695981039346656037ull;
        const auto add = [&](std::uint64_t v) { h = (h ^ v) * 1099511628211ull; };
        for (const scene::WorldClass& w : frame_.classes) add(w.hidden);
        for (const scene::WorldInstance& i : frame_.instances) add(i.zone_groups == 0);
        add(movers_), add(windy_), add(std::bit_cast<std::uint32_t>(now_->frame.view.lod_distance));
        still_ = h | 1;
    }
    Kept& kept = kept_[static_cast<std::size_t>(k)];
    const scene::CastView map = look::cast_view(c);
    const scene::Vec3 eye = now_->frame.view.eye, from{eye.x - kept.eye.x, eye.y - kept.eye.y, eye.z - kept.eye.z};
    // (the details are by the distance from the eye: they change within a tenth of the way to where the cascade ends)
    const float far_enough = 0.1f * look::kCascadeSplits[k];
    if (kept.of == still_ && from.x * from.x + from.y * from.y + from.z * from.z <= far_enough * far_enough) kept.now = kept.map.window(map, c.texels);
    if (!kept.now) {
        // One that served only a few frames was not worth drawing: the next waits, longer each time
        if (kept.wait > 0) {
            --kept.wait;
            return;
        }
        kept.pause = kept.uses < 8 ? std::min(2 * kept.pause + 2, 30u) : 0;
        kept.wait = kept.pause, kept.uses = 0, kept.of = 0;
        if (!draw_kept(cmd, slot, kept, map, c.texels)) return;
        kept.of = still_, kept.eye = eye;
        kept.now = kept.map.window(map, c.texels);
    }
    ++kept.uses;
}

bool LevelCaster::draw_kept(const void* cmd, int slot, Kept& kept, const scene::CastView& map, int texels) {
    kept.map = scene::KeptMap::round(map, texels);
    const auto side = static_cast<std::uint32_t>(kept.map.texels);
    if (side == 0 || side > device_.caps().max_image) return false;
    if (kept.image == nullptr || kept.image->w != side) {
        if (kept.image != nullptr) dropped_.push_back({kept.image, slots_});
        kept.image = device_.make_image(gpu::ImageKind::Depth, side, side, 1, 1);
        if (kept.image == nullptr) return false;
    }
    const scene::View& view = now_->frame.view;
    scene::cull_casters({frame_.classes, frame_.instances, {}, loaded_->boxes, 0}, view, kept.map.box, list_);
    scene::keep_casters(list_, frame_.instances, view, kept.map.box, {kept.map.texels, look::kCascadeSplits[look::kCascades - 1], std::numeric_limits<float>::infinity()});
    scene::keep_items(list_, [&](const scene::Item& i, const scene::Group& g) { return stays(i, frame_.classes[g.cls]); });
    device_.begin_external(cmd, slot, false);
    const float none = 1.0f;
    const bool good = device_.begin_depth(kept.image, 0, &none);
    if (good) {
        cast(drawer_.renderer(), list_, kept.map.box);
        device_.end_rendering();
        device_.sample(kept.image);
        ++stats_.kept_drawn;
    }
    device_.end_external();
    return good;
}

void LevelCaster::draw(const void* cmd, int slot, std::uint32_t depth, const look::Cascade& c, int k) {
    if (!now_) return;
    const Kept* const kept = k >= 0 && k < look::kCascades && kept_[static_cast<std::size_t>(k)].now ? &kept_[static_cast<std::size_t>(k)] : nullptr;
    const scene::CastView map = look::cast_view(c);
    const scene::MapReach reach{c.texels, look::kCascadeSplits[look::kCascades - 1]};
    const scene::View& view = now_->frame.view;
    scene::cull_casters({frame_.classes, frame_.instances, {}, loaded_->boxes, 0}, view, map, list_);
    scene::keep_casters(list_, frame_.instances, view, map, reach);
    if (kept != nullptr) scene::keep_items(list_, [&](const scene::Item& i, const scene::Group& g) { return !stays(i, frame_.classes[g.cls]); });
    moby_list_.items.clear(), moby_list_.groups.clear();
    if (!mobys_.empty()) {
        scene::cull_casters(mobys_, view, map, moby_list_);
        scene::keep_casters(moby_list_, mobys_, view, map, reach);
    }
    device_.begin_external(cmd, slot, false);
    if (device_.join_rendering(0, depth, 0)) {
        if (kept != nullptr) {
            struct Push {
                std::int32_t from[2];
                float depth[2];
            } push{{kept->now->x, kept->now->y}, {kept->now->times, kept->now->plus}};
            gpu::PipeKey key;
            key.vs = cover_, key.fs = cast_ + scene::kCastKeptFrag;
            key.depth_test = 3 + 1, key.depth_write = 1, key.write_mask = 0;
            gpu::Bindings b;
            b.frame = kept->image;
            b.push_size = sizeof push;
            std::memcpy(b.push, &push, sizeof push);
            if (device_.draw(key, b, 0, 3)) ++stats_.kept;
        }
        cast(drawer_.renderer(), list_, map);
        if (!moby_list_.items.empty()) cast(moby_drawer_.renderer(), moby_list_, map);
        device_.leave_rendering();
        ++stats_.maps, stats_.things += list_.items.size(), stats_.mobys += moby_list_.items.size();
    }
    device_.end_external();
}

}  // namespace rac::level
