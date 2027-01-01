// tests/d3d12/test.cpp <vulkan|d3d12> <out.rgba>, or d3d12 pipelines (every pipeline made, nothing drawn): what the games' renderers record beyond rac1's, drawn headless by one backend of rac::vk and
// checked against pixels worked out here: vkCmdCopyBufferToImage (a texture array's levels, rows tightly packed at any offset),
// vkCmdDraw with a first vertex and a first instance, vkCmdDrawIndirect of many commands (some empty), indirect draws of both kinds
// that end with their buffer and, for Direct3D 12 alone, that go past it, and a part of a depth image read back, waited for and fenced. The picture is written too, for run.sh to compare the two backends byte by byte.
#include <rac/vk/vk_backend.h>
#include <rac/vk/vk_context.h>
#if defined(_WIN32)
#include <rac/vk/d3d12/d3d12_host.h>
#endif
#include <test_shaders.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <tuple>

namespace vk = rac::vk;
#if defined(_WIN32)
namespace test {
void register_d3d12_shaders();  // (the generated table)
}
#endif

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}
constexpr uint32_t kW = 200, kH = 120;  // (rows that are not a multiple of 256 bytes)
constexpr uint32_t kLayers = 4;

// texel (x, y) of a level of a layer
uint32_t texel(uint32_t size, uint32_t layer, uint32_t level, uint32_t x, uint32_t y) {
    return (40 + 50 * layer) | ((255 - 60 * level) << 8) | (((x * 3 + y * 5 + size) & 0xFF) << 16) | 0xFF000000u;
}
// all the layers and levels in one buffer from the frame's ring, tightly packed, at an offset that is a multiple of 4 alone
void upload(vk::GpuImage& img, uint32_t w, uint32_t h, uint32_t levels) {
    check(vk::create_image(w, h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, img, kLayers, 0,
                           VK_IMAGE_VIEW_TYPE_2D_ARRAY, levels),
          "the texture array");
    size_t total = 0;
    for (uint32_t l = 0; l < levels; ++l) total += static_cast<size_t>(w >> l) * (h >> l) * kLayers;
    const vk::RingAlloc ra = vk::alloc_ring(total * 4 + 4, 16);
    auto* px = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(ra.ptr) + 4);
    std::vector<VkBufferImageCopy> regions;
    size_t at = 0;
    for (uint32_t l = 0; l < levels; ++l) {  // (a region of all the layers)
        VkBufferImageCopy c{};
        c.bufferOffset = ra.offset + 4 + at * 4;
        c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, kLayers};
        c.imageExtent = {w >> l, h >> l, 1};
        regions.push_back(c);
        for (uint32_t layer = 0; layer < kLayers; ++layer)
            for (uint32_t y = 0; y < h >> l; ++y)
                for (uint32_t x = 0; x < w >> l; ++x) px[at++] = texel(w, layer, l, x, y);
    }
    vk::end_rendering();
    vk::transition_image(vk::cmd(), img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdCopyBufferToImage(vk::cmd(), ra.buffer, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<uint32_t>(regions.size()), regions.data());
    vk::transition_image(vk::cmd(), img, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

struct Rect {
    float x0, y0, x1, y1;
};
struct Push {
    float w, h, z, level;
};
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) return std::fprintf(stderr, "test <vulkan|d3d12> <out.rgba>\n"), 2;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (std::strcmp(argv[1], "d3d12") == 0) {
#if defined(_WIN32)
        test::register_d3d12_shaders();
        vk::select_backend(vk::Backend::kD3D12);
#else
        return std::fprintf(stderr, "no Direct3D 12 here\n"), 2;
#endif
    }
#if defined(_WIN32)
    rac::d3d12::set_start_shaders({"kPullVs"});
#endif
    if (!vk::init(nullptr, false, true)) return std::fprintf(stderr, "init: %s\n", vk::init_failure_text().c_str()), 1;
#if defined(_WIN32)
    if (std::strcmp(argv[1], "d3d12") == 0 && std::strcmp(argv[2], "pipelines") == 0) {
        const int failed = rac::d3d12::check_every_pipeline();
        vk::shutdown();
        return failed == 0 ? 0 : 1;
    }
#endif

    const VkDescriptorSetLayoutBinding b[2] = {{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
                                               {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo sl{};
    sl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    sl.bindingCount = 2;
    sl.pBindings = b;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    vkCreateDescriptorSetLayout(vk::device(), &sl, nullptr, &set_layout);
    const VkPushConstantRange pr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(Push)};
    VkPipelineLayoutCreateInfo pl{};
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &set_layout;
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pr;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    vkCreatePipelineLayout(vk::device(), &pl, nullptr, &layout);

    vk::GpuImage color{}, depth{}, tex[2]{};
    vk::create_image(kW, kH, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT, color);
    vk::create_image(kW, kH, VK_FORMAT_D32_SFLOAT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_IMAGE_ASPECT_DEPTH_BIT, depth);

    // the rectangles: 0..23 in a grid of 8 x 3, 20 x 20 pixels each, 24 apart; 24: the depth's, at 7,81 .. 107,113
    std::vector<Rect> rects;
    for (int i = 0; i < 24; ++i) {
        const float x = static_cast<float>(4 + (i % 8) * 24), y = static_cast<float>(4 + (i / 8) * 24);
        rects.push_back({x, y, x + 20, y + 20});
    }
    rects.push_back({7, 81, 107, 113});
    // 25, 26: the draws whose commands end with their buffer; 27, 28: those whose commands go past it, never drawn
    for (int i = 0; i < 4; ++i) {
        const float x = static_cast<float>(134 + (i % 2) * 24), y = static_cast<float>(76 + (i / 2) * 22);
        rects.push_back({x, y, x + 20, y + 20});
    }

    std::vector<uint8_t> want(kW * kH * 4), got(kW * kH * 4);
    for (size_t i = 0; i < want.size(); i += 4) want[i + 3] = 255;
    struct Shade {
        int group;
        uint32_t instance, tex, level;
    };
    std::vector<Shade> shades;

    vk::begin_frame(kW, kH, 0, 0, 0);
    upload(tex[0], 16, 16, 3);  // (rows never as Direct3D 12 wants them)
    upload(tex[1], 64, 64, 2);  // (level 0's are, by their length)
    const vk::RingAlloc sb = vk::alloc_ring(rects.size() * sizeof(Rect), 256);
    std::memcpy(sb.ptr, rects.data(), rects.size() * sizeof(Rect));
    VkDescriptorSet sets[2];
    for (int i = 0; i < 2; ++i) {
        sets[i] = vk::alloc_descriptor_set(set_layout);
        const VkDescriptorBufferInfo bi{sb.buffer, sb.offset, rects.size() * sizeof(Rect)};
        const VkDescriptorImageInfo ii{vk::get_sampler(VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                                       false, VK_COMPARE_OP_LESS_OR_EQUAL, 1.0f, VK_SAMPLER_MIPMAP_MODE_NEAREST, 8.0f),
                                       tex[i].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w[2]{};
        w[0].sType = w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[0].dstSet = w[1].dstSet = sets[i];
        w[0].descriptorCount = w[1].descriptorCount = 1;
        w[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[0].pBufferInfo = &bi;
        w[1].dstBinding = 1;
        w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[1].pImageInfo = &ii;
        vkUpdateDescriptorSets(vk::device(), 2, w, 0, nullptr);
    }
    vk::GraphicsPipelineDesc d{};
    d.layout = layout;
    d.vs = vk::create_shader_module(test::shaders::kPullVs, sizeof(test::shaders::kPullVs));
    d.fs = vk::create_shader_module(test::shaders::kTexFs, sizeof(test::shaders::kTexFs));
    d.color_format = VK_FORMAT_R8G8B8A8_UNORM;
    d.depth_format = VK_FORMAT_D32_SFLOAT;
    d.has_stencil_attachment = false;
    d.formats_from_desc = true;
    d.depth_compare = VK_COMPARE_OP_ALWAYS;
    const VkPipeline pipe = vk::create_graphics_pipeline(d);
    check(pipe != VK_NULL_HANDLE, "the pipeline");

    vk::RenderTarget rt{};
    rt.color_view = color.view;
    rt.color_image = color.image;
    rt.color_format = color.format;
    rt.depth_view = depth.view;
    rt.depth_image = depth.image;
    rt.depth_format = depth.format;
    rt.width = kW;
    rt.height = kH;
    vk::transition_image(vk::cmd(), color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    vk::transition_image(vk::cmd(), depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    const float black[4] = {0, 0, 0, 1};
    vk::push_target(rt, true, black, true, 1.0f);
    vk::set_viewport(0, 0, kW, kH);
    vk::set_scissor(false);
    const VkCommandBuffer cb = vk::cmd();
    auto bind = [&](uint32_t t, uint32_t level, float z) {
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &sets[t], 0, nullptr);
        const Push p{kW, kH, z, static_cast<float>(level)};
        vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof p, &p);
    };
    vk::ensure_rendering();
    // rectangles 0..4 drawn with a first vertex and a first instance
    for (uint32_t i = 0; i < 5; ++i) {
        bind(0, i % 3, 0.5f);
        vkCmdDraw(cb, 6, 1, i * 6, i);
        shades.push_back({static_cast<int>(i), i, 0, i % 3});
    }
    // 5..23 by indirect draws: one call of twelve commands, a call of one, a call of six with a stride of 32 bytes; the empty ones between
    uint32_t next = 5;
    for (const auto& [n, stride, t, level] : {std::tuple{12u, 16u, 1u, 0u}, std::tuple{1u, 16u, 0u, 2u}, std::tuple{6u, 32u, 1u, 1u}}) {
        const vk::RingAlloc ra = vk::alloc_ring(2ull * n * stride, 16);
        for (uint32_t i = 0; i < 2 * n; ++i) {
            const VkDrawIndirectCommand c{i % 2 == 0 ? 6u : (i % 4 == 1 ? 0u : 6u), i % 2 == 0 ? 1u : (i % 4 == 1 ? 1u : 0u), (next + i / 2) * 6, next % 7 + i / 2};
            std::memcpy(static_cast<uint8_t*>(ra.ptr) + static_cast<size_t>(i) * stride, &c, sizeof c);
            if (i % 2 == 0) shades.push_back({static_cast<int>(next + i / 2), c.firstInstance, t, level});
        }
        bind(t, level, 0.5f);
        vkCmdDrawIndirect(cb, ra.buffer, ra.offset, 2 * n, stride);
        next += n;
    }
    // two commands each at the end of a buffer of 256 bytes (the layer makes every buffer a multiple of that), plain and indexed: both drawn by their first command (the second is empty). Then
    // the same with one command more than the buffer holds, which Vulkan does not allow: Direct3D 12 alone, and nothing of it is drawn
    vk::GpuBuffer ends[4]{}, index{};
    constexpr VkMemoryPropertyFlags kHost = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    check(vk::create_buffer(6 * 4, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, kHost, index, true), "the index buffer");
    for (uint32_t i = 0; i < 6; ++i) static_cast<uint32_t*>(index.mapped)[i] = i;
    for (uint32_t i = 0; i < (std::strcmp(argv[1], "d3d12") == 0 ? 4u : 2u); ++i) {
        const bool indexed = i % 2 != 0, past = i >= 2;
        const uint32_t rect = 25 + i, stride = indexed ? sizeof(VkDrawIndexedIndirectCommand) : sizeof(VkDrawIndirectCommand);
        const VkDrawIndirectCommand plain[2] = {{6, 1, rect * 6, i}, {0, 1, 0, 0}};
        const VkDrawIndexedIndirectCommand with_index[2] = {{6, 1, 0, static_cast<int32_t>(rect * 6), i}, {0, 1, 0, 0, 0}};
        check(vk::create_buffer(256, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, kHost, ends[i], true), "a buffer of commands");
        const uint32_t from = 256 - 2 * stride;
        std::memcpy(static_cast<uint8_t*>(ends[i].mapped) + from, indexed ? static_cast<const void*>(with_index) : plain, 2 * stride);
        bind(0, 0, 0.5f);
        if (indexed) {
            vkCmdBindIndexBuffer(cb, index.buffer, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexedIndirect(cb, ends[i].buffer, from, past ? 3 : 2, stride);
        } else {
            vkCmdDrawIndirect(cb, ends[i].buffer, from, past ? 3 : 2, stride);
        }
        if (!past) shades.push_back({static_cast<int>(rect), i, 0, 0});
    }
    // the depth's rectangle; an ordinary draw after the indirect ones: its own first vertex and instance
    bind(0, 0, 0.25f);
    vkCmdDraw(cb, 6, 1, 24 * 6, 3);
    shades.push_back({24, 3, 0, 0});

    // the depth's part 100,100 .. 130,117 read back inside the frame, both ways: 0.625 inside the rectangle (its z of 0.25 in OpenGL's range), 1 outside it
    vk::FencedRead fr{};
    check(vk::read_image_region_fenced(depth, VK_IMAGE_ASPECT_DEPTH_BIT, 100, 100, 30, 17, 4, fr), "a fenced read of a part of the depth");
    std::vector<float> z(30 * 17, -1.0f), z2(30 * 17, -1.0f);
    vk::read_fenced_take(fr, z.data());
    vk::read_image_region(depth, VK_IMAGE_ASPECT_DEPTH_BIT, 100, 100, 30, 17, 4, z2.data());
    int bad = 0;
    for (int y = 0; y < 17; ++y)
        for (int x = 0; x < 30; ++x) bad += z[static_cast<size_t>(y * 30 + x)] != (x < 7 && y < 13 ? 0.625f : 1.0f);
    if (bad != 0) std::printf("     %d of %zu; the corners %g %g %g %g\n", bad, z.size(), z[0], z[29], z[16 * 30], z[16 * 30 + 29]);
    check(bad == 0, "the depths of the part are its own");
    check(z == z2, "the waited read gives the same");
    vk::pop_target();
    vk::read_image_region(color, VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, kW, kH, 4, got.data());
    vk::read_fenced_free(fr);
    vk::end_frame();
    for (vk::GpuBuffer& e : ends)
        if (e.buffer != VK_NULL_HANDLE) vk::destroy_buffer(e);
    vk::destroy_buffer(index);

    for (const Shade& s : shades) {
        const Rect& r = rects[static_cast<size_t>(s.group)];
        const uint32_t size = s.tex == 0 ? 16 : 64, n = size >> s.level;
        const float col[3] = {1.0f, 1.0f - static_cast<float>(s.instance) / 16.0f, static_cast<float>(s.group) / 32.0f};
        for (int y = static_cast<int>(r.y0); y < static_cast<int>(r.y1); ++y)
            for (int x = static_cast<int>(r.x0); x < static_cast<int>(r.x1); ++x) {
                const uint32_t tx = static_cast<uint32_t>(((static_cast<float>(x) + 0.5f - r.x0) / (r.x1 - r.x0) + 0.0015f) * static_cast<float>(n));
                const uint32_t ty = static_cast<uint32_t>(((static_cast<float>(y) + 0.5f - r.y0) / (r.y1 - r.y0) + 0.0015f) * static_cast<float>(n));
                const uint32_t t = texel(size, s.instance % 4, s.level, tx, ty);
                for (int c = 0; c < 3; ++c)
                    want[(static_cast<size_t>(y) * kW + static_cast<size_t>(x)) * 4 + static_cast<size_t>(c)] =
                        static_cast<uint8_t>(std::lround(static_cast<float>((t >> (8 * c)) & 0xFF) * col[c]));
            }
    }
    int off = 0, most = 0;
    for (size_t i = 0; i < want.size(); ++i) {
        const int e = std::abs(want[i] - got[i]);
        most = std::max(most, e);
        if (e > 1 && off++ < 5)
            std::printf("     pixel %zu,%zu channel %zu: %d, should be %d\n", i / 4 % kW, i / 4 / kW, i % 4, got[i], want[i]);
    }
    std::printf("     the picture: %d values off by more than 1, the most %d\n", off, most);
    check(off == 0, "the picture is the one worked out");

    // A frame of 560 draws, each with a set of its own whose rectangle is in the ring by itself; the pipeline, the push constants,
    // the viewport and the scissor bound once before them all. run.sh draws it with the Direct3D 12 layer's rings made so small
    // that both are full many times inside the frame, in a draw's middle too: nothing bound may be lost
    std::vector<uint8_t> many(kW * kH * 4), many_want(kW * kH * 4);
    for (size_t i = 0; i < many_want.size(); i += 4) many_want[i + 3] = 255;
    vk::begin_frame(kW, kH, 0, 0, 0);
    vk::push_target(rt, true, black, true, 1.0f);
    vk::set_viewport(0, 0, kW, kH);
    vk::set_scissor(false);
    vk::ensure_rendering();
    const VkCommandBuffer cb2 = vk::cmd();
    const VkViewport shifted{0, 8, static_cast<float>(kW), static_cast<float>(kH), 0, 1};
    const VkRect2D cut{{0, 0}, {kW - 12, kH}};
    vkCmdSetViewport(cb2, 0, 1, &shifted);
    vkCmdSetScissor(cb2, 0, 1, &cut);
    vkCmdBindPipeline(cb2, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    const Push once{kW, kH, 0.5f, 0.0f};
    vkCmdPushConstants(cb2, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof once, &once);
    for (uint32_t i = 0; i < 560; ++i) {
        const Rect r{static_cast<float>(i % 40 * 5), static_cast<float>(i / 40 * 8), static_cast<float>(i % 40 * 5 + 5), static_cast<float>(i / 40 * 8 + 8)};
        const vk::RingAlloc ra = vk::alloc_ring(sizeof r, 256);
        std::memcpy(ra.ptr, &r, sizeof r);
        const VkDescriptorSet set = vk::alloc_descriptor_set(set_layout);
        const VkDescriptorBufferInfo bi{ra.buffer, ra.offset, sizeof r};
        const VkDescriptorImageInfo ii{vk::get_sampler(VK_FILTER_NEAREST, VK_FILTER_NEAREST, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                                       false, VK_COMPARE_OP_LESS_OR_EQUAL, 1.0f, VK_SAMPLER_MIPMAP_MODE_NEAREST, 8.0f),
                                       tex[i % 2].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w[2]{};
        w[0].sType = w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[0].dstSet = w[1].dstSet = set;
        w[0].descriptorCount = w[1].descriptorCount = 1;
        w[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w[0].pBufferInfo = &bi;
        w[1].dstBinding = 1;
        w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[1].pImageInfo = &ii;
        vkUpdateDescriptorSets(vk::device(), 2, w, 0, nullptr);
        vkCmdBindDescriptorSets(cb2, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, nullptr);
        vkCmdDraw(cb2, 6, 1, 0, i % 16);
        const uint32_t n = i % 2 == 0 ? 16 : 64;
        const float col[3] = {1.0f, 1.0f - static_cast<float>(i % 16) / 16.0f, 0.0f};
        for (uint32_t y = 0; y < 8; ++y)
            for (uint32_t x = 0; x < 5; ++x) {
                const uint32_t px = i % 40 * 5 + x, py = i / 40 * 8 + 8 + y;
                if (px >= kW - 12) continue;
                const uint32_t t = texel(n, i % 4, 0, static_cast<uint32_t>(((static_cast<float>(x) + 0.5f) / 5.0f + 0.0015f) * static_cast<float>(n)),
                                         static_cast<uint32_t>(((static_cast<float>(y) + 0.5f) / 8.0f + 0.0015f) * static_cast<float>(n)));
                for (uint32_t c = 0; c < 3; ++c)
                    many_want[(static_cast<size_t>(py) * kW + px) * 4 + c] = static_cast<uint8_t>(std::lround(static_cast<float>((t >> (8 * c)) & 0xFF) * col[c]));
            }
    }
    vk::pop_target();
    vk::read_image_region(color, VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, kW, kH, 4, many.data());
    vk::end_frame();
    off = 0;
    for (size_t i = 0; i < many.size(); ++i)
        if (std::abs(many_want[i] - many[i]) > 1 && off++ < 5)
            std::printf("     pixel %zu,%zu channel %zu: %d, should be %d\n", i / 4 % kW, i / 4 / kW, i % 4, many[i], many_want[i]);
    check(off == 0, "560 draws with a set each: every one drawn");
    if (FILE* f = std::fopen(argv[2], "wb")) {
        std::fwrite(got.data(), 1, got.size(), f);
        std::fwrite(many.data(), 1, many.size(), f);
        std::fclose(f);
    }
    vk::wait_idle();
    vk::shutdown();
    std::printf("%s: %s\n", argv[1], g_failed == 0 ? "passed" : "FAILED");
    return g_failed == 0 ? 0 : 1;
}
