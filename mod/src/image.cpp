#include "image.hpp"

#include <Geode/utils/file.hpp>

#include <algorithm>
#include <array>
#include <cmath>

// stb is compiled into this file only, with every function static so nothing clashes with
// another mod that bundles its own copy.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#include <stb_image.h>
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

using namespace geode::prelude;

namespace skins {
    namespace {
        // Box-filter shrink so the long side is at most maxSide; colours are weighted by alpha.
        Pixels shrink(uint8_t const* src, int w, int h, int maxSide) {
            int longest = std::max(w, h);
            if (longest <= maxSide) {
                return Pixels{w, h, std::vector<uint8_t>(src, src + size_t(w) * h * 4)};
            }
            double scale = double(maxSide) / longest;
            int nw = std::max(1, int(std::lround(w * scale)));
            int nh = std::max(1, int(std::lround(h * scale)));
            Pixels out{nw, nh, std::vector<uint8_t>(size_t(nw) * nh * 4)};

            for (int y = 0; y < nh; ++y) {
                int y0 = int(int64_t(y) * h / nh);
                int y1 = std::max(y0 + 1, int(int64_t(y + 1) * h / nh));
                for (int x = 0; x < nw; ++x) {
                    int x0 = int(int64_t(x) * w / nw);
                    int x1 = std::max(x0 + 1, int(int64_t(x + 1) * w / nw));
                    uint64_t r = 0, g = 0, b = 0, a = 0, n = 0;
                    for (int sy = y0; sy < y1; ++sy) {
                        auto p = src + (size_t(sy) * w + x0) * 4;
                        for (int sx = x0; sx < x1; ++sx, p += 4) {
                            r += p[0] * p[3];
                            g += p[1] * p[3];
                            b += p[2] * p[3];
                            a += p[3];
                            ++n;
                        }
                    }
                    auto dst = &out.rgba[(size_t(y) * nw + x) * 4];
                    if (a > 0) {
                        dst[0] = uint8_t(r / a);
                        dst[1] = uint8_t(g / a);
                        dst[2] = uint8_t(b / a);
                    }
                    dst[3] = uint8_t(a / n);
                }
            }
            return out;
        }

        // Premultiplied running total of samples.
        struct Sample {
            float r = 0.f, g = 0.f, b = 0.f, a = 0.f;
        };

        // Bilinear sample at a point in pixel units (pixel centres at i + 0.5), clamped to the edges.
        void addSample(Pixels const& src, float x, float y, Sample& acc) {
            float fx = std::clamp(x - 0.5f, 0.f, float(src.width - 1));
            float fy = std::clamp(y - 0.5f, 0.f, float(src.height - 1));
            int x0 = int(fx), y0 = int(fy);
            int x1 = std::min(x0 + 1, src.width - 1);
            int y1 = std::min(y0 + 1, src.height - 1);
            float tx = fx - x0, ty = fy - y0;

            auto add = [&](int px, int py, float weight) {
                auto p = &src.rgba[(size_t(py) * src.width + px) * 4];
                float a = p[3] / 255.f * weight;
                acc.r += p[0] / 255.f * a;
                acc.g += p[1] / 255.f * a;
                acc.b += p[2] / 255.f * a;
                acc.a += a;
            };
            add(x0, y0, (1.f - tx) * (1.f - ty));
            add(x1, y0, tx * (1.f - ty));
            add(x0, y1, (1.f - tx) * ty);
            add(x1, y1, tx * ty);
        }

        // Shape building blocks. Coordinates run from -1 to 1 across the icon, y pointing up; each
        // returns the distance to the block's edge, positive inside. Overlapping blocks join with max.
        struct Pt {
            float x, y;
        };

        float box(float u, float v, float cx, float cy, float hx, float hy, float r) {
            float qx = std::abs(u - cx) - (hx - r);
            float qy = std::abs(v - cy) - (hy - r);
            float ox = std::max(qx, 0.f), oy = std::max(qy, 0.f);
            return r - std::sqrt(ox * ox + oy * oy) - std::min(std::max(qx, qy), 0.f);
        }

        float circle(float u, float v, float cx, float cy, float r) {
            return r - std::hypot(u - cx, v - cy);
        }

        // close enough to a true distance for edges and outlines
        float ellipse(float u, float v, float cx, float cy, float rx, float ry) {
            return (1.f - std::hypot((u - cx) / rx, (v - cy) / ry)) * std::min(rx, ry);
        }

        // a thick line with round ends
        float segment(float u, float v, Pt a, Pt b, float r) {
            float px = u - a.x, py = v - a.y, ex = b.x - a.x, ey = b.y - a.y;
            float h = std::clamp((px * ex + py * ey) / (ex * ex + ey * ey), 0.f, 1.f);
            return r - std::hypot(px - ex * h, py - ey * h);
        }

        // any polygon, convex or not (Inigo Quilez's polygon distance)
        template <size_t N>
        float polygon(float u, float v, std::array<Pt, N> const& pts) {
            float d = (u - pts[0].x) * (u - pts[0].x) + (v - pts[0].y) * (v - pts[0].y);
            float sign = 1.f;
            for (size_t i = 0, j = N - 1; i < N; j = i, ++i) {
                float ex = pts[j].x - pts[i].x, ey = pts[j].y - pts[i].y;
                float wx = u - pts[i].x, wy = v - pts[i].y;
                float h = std::clamp((wx * ex + wy * ey) / (ex * ex + ey * ey), 0.f, 1.f);
                float bx = wx - ex * h, by = wy - ey * h;
                d = std::min(d, bx * bx + by * by);
                bool c1 = v >= pts[i].y, c2 = v < pts[j].y, c3 = ex * wy > ey * wx;
                if ((c1 && c2 && c3) || (!c1 && !c2 && !c3)) sign = -sign;
            }
            return -sign * std::sqrt(d);
        }

        std::array<Pt, 10> const& starPoints() {
            static auto const pts = [] {
                std::array<Pt, 10> out{};
                for (int i = 0; i < 10; ++i) {
                    float angle = 3.14159265f / 2.f + i * 3.14159265f / 5.f;
                    float r = i % 2 ? 0.45f : 1.f;
                    out[i] = {r * std::cos(angle), r * std::sin(angle)};
                }
                return out;
            }();
            return pts;
        }

        float shapeDistance(Shape shape, float u, float v) {
            switch (shape) {
                case Shape::Square:
                    return box(u, v, 0.f, 0.f, 1.f, 1.f, 0.f);
                case Shape::Circle:
                    return circle(u, v, 0.f, 0.f, 1.f);
                case Shape::Arrow:  // the wave's dart, pointing the way you fly
                    return polygon<4>(u, v, {{{-0.9f, 0.9f}, {1.f, 0.f}, {-0.9f, -0.9f}, {-0.45f, 0.f}}});
                case Shape::Ship: {
                    float w = v + 0.05f;
                    float hull = polygon<8>(u, w, {{
                        {-0.85f, -0.62f}, {0.6f, -0.62f}, {1.f, -0.15f}, {0.6f, 0.2f},
                        {-0.5f, 0.2f}, {-0.7f, 0.72f}, {-1.f, 0.72f}, {-1.f, -0.3f},
                    }});
                    return std::max(hull, circle(u, w, 0.05f, 0.2f, 0.5f));  // cockpit
                }
                case Shape::Ufo:
                    return std::max(ellipse(u, v, 0.f, -0.28f, 1.f, 0.42f), circle(u, v, 0.f, 0.02f, 0.62f));
                case Shape::Diamond:
                    return polygon<4>(u, v, {{{0.f, 1.f}, {1.f, 0.f}, {0.f, -1.f}, {-1.f, 0.f}}});
                case Shape::Capsule:
                    return box(u, v, 0.f, 0.f, 0.62f, 1.f, 0.62f);
                case Shape::Robot:
                    return std::max({
                        box(u, v, 0.f, 0.22f, 0.82f, 0.72f, 0.3f),         // body
                        box(u, v, -0.45f, -0.72f, 0.2f, 0.3f, 0.08f),      // legs
                        box(u, v, 0.45f, -0.72f, 0.2f, 0.3f, 0.08f),
                    });
                case Shape::Spider:
                    return std::max({
                        ellipse(u, v, 0.f, 0.25f, 0.78f, 0.55f),           // body
                        segment(u, v, {-0.45f, 0.f}, {-0.9f, -0.88f}, 0.15f),  // legs
                        segment(u, v, {-0.18f, -0.15f}, {-0.38f, -0.9f}, 0.15f),
                        segment(u, v, {0.45f, 0.f}, {0.9f, -0.88f}, 0.15f),
                        segment(u, v, {0.18f, -0.15f}, {0.38f, -0.9f}, 0.15f),
                    });
                case Shape::Hexagon:
                    return polygon<6>(u, v, {{
                        {1.f, 0.f}, {0.5f, 0.866f}, {-0.5f, 0.866f}, {-1.f, 0.f}, {-0.5f, -0.866f}, {0.5f, -0.866f},
                    }});
                case Shape::Star:
                    return polygon<10>(u, v + 0.095f, starPoints());
                case Shape::Heart:
                    return std::max({
                        circle(u, v, -0.46f, 0.38f, 0.52f),
                        circle(u, v, 0.46f, 0.38f, 0.52f),
                        polygon<3>(u, v, {{{-0.93f, 0.2f}, {0.93f, 0.2f}, {0.f, -0.95f}}}),
                    });
                default:  // Rounded, and Gamemode when nobody picked a gamemode for it
                    return box(u, v, 0.f, 0.f, 1.f, 1.f, 0.44f);
            }
        }

        // Distance in pixels from a point (relative to the centre, y down) to the shape's edge, positive inside.
        float insideDistance(Shape shape, float px, float py, float half) {
            return shapeDistance(shape, px / half, -py / half) * half;
        }

        // Width of the black outline, in pixels, on an icon `size` pixels wide.
        float outlineWidth(int size) {
            return size * 0.055f;
        }

        struct ShapeInfo {
            Shape shape;
            char const* name;
        };

        constexpr ShapeInfo SHAPES[] = {
            {Shape::Gamemode, "Gamemode"}, {Shape::BaseIcon, "Base icon"},
            {Shape::AnyIcon, "Any icon"},  {Shape::Drawn, "Drawn"},
            {Shape::Rounded, "Rounded"},   {Shape::Square, "Square"},
            {Shape::Circle, "Circle"},     {Shape::Arrow, "Arrow"},     {Shape::Ship, "Ship"},
            {Shape::Ufo, "UFO"},           {Shape::Diamond, "Diamond"}, {Shape::Capsule, "Capsule"},
            {Shape::Robot, "Robot"},       {Shape::Spider, "Spider"},   {Shape::Hexagon, "Hexagon"},
            {Shape::Star, "Star"},         {Shape::Heart, "Heart"},
        };
    }

    std::vector<Shape> const& shapeChoices() {
        static std::vector<Shape> const shapes = [] {
            std::vector<Shape> out;
            for (auto& info : SHAPES) out.push_back(info.shape);
            return out;
        }();
        return shapes;
    }

    char const* shapeName(Shape shape) {
        for (auto& info : SHAPES) {
            if (info.shape == shape) return info.name;
        }
        return "Rounded";
    }

    std::optional<Shape> shapeFromName(std::string_view name) {
        for (auto& info : SHAPES) {
            if (name == info.name) return info.shape;
        }
        return std::nullopt;
    }

    Result<Pixels> decodeImage(Path const& path, int maxSide) {
        auto read = file::readBinary(path);
        if (read.isErr()) {
            return Err(fmt::format("Couldn't open the file: {}", read.unwrapErr()));
        }
        auto bytes = std::move(read).unwrap();
        if (bytes.empty() || bytes.size() > size_t(INT32_MAX)) {
            return Err(std::string("The file is empty or too big"));
        }

        int w = 0, h = 0, channels = 0;
        stbi_uc* data = stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &channels, 4);
        if (!data) {
            return Err(fmt::format("Can't read this picture ({}). Try a PNG or JPG.", stbi_failure_reason()));
        }
        auto px = shrink(data, w, h, maxSide);
        stbi_image_free(data);
        return Ok(std::move(px));
    }

    Mask maskFromAlpha(Pixels const& img, float cx, float cy, float side, int size) {
        if (size <= 0 || side <= 0.f || img.width <= 0 || img.height <= 0) return {};
        std::vector<float> cover(size_t(size) * size, 0.f);

        // each mask pixel averages a grid of points over the picture pixels it covers
        float step = side / size;
        float left = cx - side / 2.f, top = cy - side / 2.f;
        int taps = std::clamp(int(std::ceil(step)) * 2, 2, 12);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                int sum = 0;
                for (int ty = 0; ty < taps; ++ty) {
                    int sy = int(std::floor(top + (y + (ty + 0.5f) / taps) * step));
                    if (sy < 0 || sy >= img.height) continue;
                    for (int tx = 0; tx < taps; ++tx) {
                        int sx = int(std::floor(left + (x + (tx + 0.5f) / taps) * step));
                        if (sx < 0 || sx >= img.width) continue;
                        sum += img.rgba[(size_t(sy) * img.width + sx) * 4 + 3];
                    }
                }
                cover[size_t(y) * size + x] = sum / (255.f * taps * taps);
            }
        }
        return maskFromCover(std::move(cover), size);
    }

    Mask maskFromCover(std::vector<float> cover, int size) {
        Mask out;
        if (size <= 0 || cover.size() != size_t(size) * size) return out;
        out.size = size;
        out.cover = std::move(cover);
        out.depth.assign(out.cover.size(), 0.f);

        // how deep each inside pixel is, only as far as an outline needs
        int reach = int(std::ceil(outlineWidth(size))) + 2;
        auto outside = [&](int x, int y) {
            return x < 0 || y < 0 || x >= size || y >= size || out.cover[size_t(y) * size + x] < 0.5f;
        };
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                if (outside(x, y)) continue;
                int best = reach * reach;
                for (int dy = -reach; dy <= reach; ++dy) {
                    for (int dx = -reach; dx <= reach; ++dx) {
                        int dist = dx * dx + dy * dy;
                        if (dist < best && outside(x + dx, y + dy)) best = dist;
                    }
                }
                // from this pixel's centre to the edge of the nearest outside pixel
                out.depth[size_t(y) * size + x] = std::sqrt(float(best)) - 0.5f;
            }
        }
        return out;
    }

    Pixels renderIcon(Pixels const& src, IconEdit const& edit, int size, Mask const* mask) {
        Pixels out{size, size, std::vector<uint8_t>(size_t(size) * size * 4, 0)};
        if (src.width <= 0 || src.height <= 0 || size <= 0) return out;
        if (mask && (mask->size != size || mask->cover.size() < size_t(size) * size)) mask = nullptr;

        int rot = ((edit.rotation % 4) + 4) % 4;
        float W = float(src.width), H = float(src.height);
        // photo size after rotating
        float rw = rot % 2 ? H : W;
        float rh = rot % 2 ? W : H;
        float side = std::min(rw, rh) / std::clamp(edit.zoom, 1.f, 8.f);
        float left = (rw - side) / 2.f * (1.f + std::clamp(edit.panX, -1.f, 1.f));
        float top = (rh - side) / 2.f * (1.f - std::clamp(edit.panY, -1.f, 1.f));

        // enough samples per output pixel to average the photo pixels it covers
        int taps = std::clamp(int(std::ceil(side / size)), 1, 6);
        float half = size / 2.f;
        float border = edit.outline ? outlineWidth(size) : 0.f;

        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                // d: how far inside the edge this pixel is
                float d, cover;
                if (mask) {
                    size_t i = size_t(y) * size + x;
                    cover = mask->cover[i];
                    d = mask->depth[i];
                }
                else {
                    d = insideDistance(edit.shape, x + 0.5f - half, y + 0.5f - half, half);
                    cover = std::clamp(d + 0.5f, 0.f, 1.f);
                }
                if (cover <= 0.f) continue;

                Sample s;
                for (int ty = 0; ty < taps; ++ty) {
                    for (int tx = 0; tx < taps; ++tx) {
                        float ox = x + (tx + 0.5f) / taps;
                        if (edit.flip) ox = size - ox;
                        float oy = y + (ty + 0.5f) / taps;
                        // point in the rotated photo, then back to the stored photo
                        float qx = left + ox / size * side;
                        float qy = top + oy / size * side;
                        float sx, sy;
                        switch (rot) {
                            case 1: sx = qy; sy = H - qx; break;
                            case 2: sx = W - qx; sy = H - qy; break;
                            case 3: sx = W - qy; sy = qx; break;
                            default: sx = qx; sy = qy; break;
                        }
                        addSample(src, sx, sy, s);
                    }
                }
                float n = float(taps * taps);
                float r = s.r / n, g = s.g / n, b = s.b / n, a = s.a / n;

                if (border > 0.f) {
                    // black ring just inside the edge, like GD's own icons
                    float t = std::clamp(border - d + 0.5f, 0.f, 1.f);
                    r *= 1.f - t;
                    g *= 1.f - t;
                    b *= 1.f - t;
                    a = a * (1.f - t) + t;
                }
                r *= cover;
                g *= cover;
                b *= cover;
                a *= cover;

                auto dst = &out.rgba[(size_t(y) * size + x) * 4];
                if (a > 0.f) {
                    dst[0] = uint8_t(std::clamp(r / a, 0.f, 1.f) * 255.f + 0.5f);
                    dst[1] = uint8_t(std::clamp(g / a, 0.f, 1.f) * 255.f + 0.5f);
                    dst[2] = uint8_t(std::clamp(b / a, 0.f, 1.f) * 255.f + 0.5f);
                }
                dst[3] = uint8_t(std::clamp(a, 0.f, 1.f) * 255.f + 0.5f);
            }
        }
        return out;
    }

    Result<> savePng(Pixels const& img, Path const& path) {
        std::vector<uint8_t> png;
        auto write = [](void* ctx, void* data, int size) {
            auto out = static_cast<std::vector<uint8_t>*>(ctx);
            auto bytes = static_cast<uint8_t*>(data);
            out->insert(out->end(), bytes, bytes + size);
        };
        if (!stbi_write_png_to_func(write, &png, img.width, img.height, 4, img.rgba.data(), img.width * 4)) {
            return Err(std::string("Couldn't encode the PNG"));
        }
        // Geode v6 reports file errors as FileError, v5 as text; turn both into text
        auto written = file::writeBinary(path, png);
        if (written.isErr()) return Err(fmt::format("{}", written.unwrapErr()));
        return Ok();
    }

    PixelTexture* PixelTexture::create(Pixels px) {
        if (px.width <= 0 || px.height <= 0 || px.rgba.size() < size_t(px.width) * px.height * 4) {
            return nullptr;
        }
        auto ret = new PixelTexture();
        ret->m_pixels = std::move(px.rgba);
        if (!ret->initWithData(
            ret->m_pixels.data(), kCCTexture2DPixelFormat_RGBA8888,
            unsigned(px.width), unsigned(px.height), CCSize(float(px.width), float(px.height))
        )) {
            delete ret;
            return nullptr;
        }
        // initWithData already sets smooth (linear) filtering
        ret->autorelease();
        return ret;
    }
}
