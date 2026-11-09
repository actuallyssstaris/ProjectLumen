#include "connect_core.hpp"

#include "png_encode.hpp"
#include "qrcodegen.h"

#include <cmath>
#include <cstddef>

bool connect_port_allowed(long port) {
  /* 9020 elfldr, 9021 elfldr remote, 9047 boot lock, 9048 daemon control */
  return port >= 1024 && port <= 65535 && port != 9020 && port != 9021 &&
         port != 9047 && port != 9048;
}

std::string connect_url(const std::string &address, int port) {
  return "http://" + address + ":" + std::to_string(port) + "/";
}

std::string connect_address(const std::string &host, const std::string &ip) {
  return host.empty() ? ip : host + ".local";
}

bool connect_hostname_valid(const std::string &name) {
  if (name.empty())
    return true;
  if (name.size() > 40 || name.front() == '-' || name.back() == '-')
    return false;
  for (char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
      return false;
  return true;
}

std::string connect_qr_name(const std::string &address, int port) {
  return "qr_" + address + "_" + std::to_string(port) + ".png";
}

namespace {

/* Signed distance from p to a box of half size h with corner radius r. */
float round_box(float px, float py, float h, float r) {
  const float qx = std::fabs(px) - (h - r), qy = std::fabs(py) - (h - r);
  const float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
  return std::sqrt(ox * ox + oy * oy) + std::fmin(std::fmax(qx, qy), 0.0f) - r;
}

/* Draws the code in the "liquid" look: a lone module is a dot, neighbours
   melt into rounded strokes with soft inner corners, the three finders are
   rounded squares, and with a logo a round hole in the middle holds it.
   module_px 0 picks the largest that fits look.max_side. */
std::vector<uint8_t> draw_qr(const std::string &text, int module_px,
                             const QrLook &look, int *side) {
  /* an IP URL needs 2-4, a 40-letter .local one 7-8 (ECC HIGH); caps the
     picture size */
  constexpr int kMaxVersion = 10;
  if (side)
    *side = 0;
  if (text.empty() || module_px < 0 || module_px > 32)
    return {};
  const bool logo = look.logo_rgba && look.logo_side > 0;
  uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(kMaxVersion)];
  uint8_t temp[qrcodegen_BUFFER_LEN_FOR_VERSION(kMaxVersion)];
  if (!qrcodegen_encodeText(text.c_str(), temp, qr,
                            logo ? qrcodegen_Ecc_HIGH : qrcodegen_Ecc_MEDIUM,
                            qrcodegen_VERSION_MIN, kMaxVersion,
                            qrcodegen_Mask_AUTO, !logo))
    return {};
  const int n = qrcodegen_getSize(qr);
  const int quiet = look.quiet < 1 ? 1 : look.quiet;
  if (module_px == 0)
    module_px = look.max_side / (n + 2 * quiet);
  if (module_px < 1)
    return {};
  const int px = (n + 2 * quiet) * module_px;

  /* the logo's round hole: 26 % of the code's width, about 5 % of its
     modules, well inside what ECC HIGH restores */
  const float hole_r = logo ? n * 0.13f : 0.0f;
  const float mid = n * 0.5f;
  const auto finder_at = [&](int mx, int my, int *ox, int *oy) {
    const int fx = mx < 7 ? 0 : mx >= n - 7 ? n - 7 : -1;
    const int fy = my < 7 ? 0 : my >= n - 7 ? n - 7 : -1;
    if (fx < 0 || fy < 0 || (fx > 0 && fy > 0))
      return false;
    *ox = fx;
    *oy = fy;
    return true;
  };
  const auto in_hole = [&](int mx, int my) {
    const float dx = mx + 0.5f - mid, dy = my + 0.5f - mid;
    return hole_r > 0 && dx * dx + dy * dy <= (hole_r + 0.5f) * (hole_r + 0.5f);
  };
  /* a data module that is drawn dark (finders and the hole are not data) */
  const auto on = [&](int mx, int my) {
    int ox, oy;
    if (mx < 0 || my < 0 || mx >= n || my >= n || finder_at(mx, my, &ox, &oy) ||
        in_hole(mx, my))
      return false;
    return qrcodegen_getModule(qr, mx, my);
  };
  /* is the point (x, y), in modules, dark */
  const auto dark_at = [&](float x, float y) {
    const int mx = static_cast<int>(std::floor(x)), my = static_cast<int>(std::floor(y));
    int ox, oy;
    if (mx >= 0 && my >= 0 && mx < n && my < n && finder_at(mx, my, &ox, &oy)) {
      const float cx = x - (ox + 3.5f), cy = y - (oy + 3.5f);
      const bool ring = round_box(cx, cy, 3.5f, 2.0f) <= 0 &&
                        round_box(cx, cy, 2.5f, 1.3f) > 0;
      return ring || round_box(cx, cy, 1.5f, 0.85f) <= 0;
    }
    const float u = x - mx, v = y - my;
    const int sx = u < 0.5f ? -1 : 1, sy = v < 0.5f ? -1 : 1;
    const float du = u - 0.5f, dv = v - 0.5f;
    const bool round = du * du + dv * dv <= 0.25f; /* inside the cell's circle */
    if (on(mx, my)) /* convex corner unless a side neighbour continues it */
      return round || on(mx + sx, my) || on(mx, my + sy);
    /* light cell: a soft fillet where two dark neighbours meet round it */
    return !round && on(mx + sx, my) && on(mx, my + sy) && on(mx + sx, my + sy);
  };

  const auto ch = [](uint32_t c, int shift) {
    return static_cast<float>((c >> shift) & 0xff);
  };
  constexpr int kSub = 4; /* 4x4 samples a pixel: smooth edges */
  std::vector<uint8_t> rgba(static_cast<size_t>(px) * px * 4, 0xff);
  for (int y = 0; y < px; ++y) {
    for (int x = 0; x < px; ++x) {
      int hits = 0;
      for (int j = 0; j < kSub; ++j)
        for (int i = 0; i < kSub; ++i)
          hits += dark_at((x + (i + 0.5f) / kSub) / module_px - quiet,
                          (y + (j + 0.5f) / kSub) / module_px - quiet);
      if (!hits)
        continue;
      const float cover = static_cast<float>(hits) / (kSub * kSub);
      const float t = static_cast<float>(x + y) / (2.0f * px);
      uint8_t *p = &rgba[(static_cast<size_t>(y) * px + x) * 4];
      for (int c = 0; c < 3; ++c) {
        const int shift = 16 - 8 * c;
        const float ink = ch(look.from, shift) + (ch(look.to, shift) - ch(look.from, shift)) * t;
        p[c] = static_cast<uint8_t>(255.0f + (ink - 255.0f) * cover + 0.5f);
      }
    }
  }

  if (logo) { /* the logo in the hole, bilinear, alpha-blended over white */
    const int size = static_cast<int>(hole_r * 2.0f * module_px);
    const int at = (px - size) / 2;
    const int ln = look.logo_side;
    for (int y = 0; y < size; ++y) {
      for (int x = 0; x < size; ++x) {
        const float fx = (x + 0.5f) * ln / size - 0.5f;
        const float fy = (y + 0.5f) * ln / size - 0.5f;
        const int x0 = fx < 0 ? 0 : static_cast<int>(fx);
        const int y0 = fy < 0 ? 0 : static_cast<int>(fy);
        const int x1 = x0 + 1 < ln ? x0 + 1 : x0, y1 = y0 + 1 < ln ? y0 + 1 : y0;
        const float ax = fx - x0 < 0 ? 0 : fx - x0, ay = fy - y0 < 0 ? 0 : fy - y0;
        float out[4];
        for (int c = 0; c < 4; ++c) {
          const auto at_px = [&](int sx, int sy) {
            return static_cast<float>(
                look.logo_rgba[(static_cast<size_t>(sy) * ln + sx) * 4 + c]);
          };
          out[c] = (at_px(x0, y0) * (1 - ax) + at_px(x1, y0) * ax) * (1 - ay) +
                   (at_px(x0, y1) * (1 - ax) + at_px(x1, y1) * ax) * ay;
        }
        const float a = out[3] / 255.0f;
        uint8_t *p = &rgba[(static_cast<size_t>(at + y) * px + at + x) * 4];
        for (int c = 0; c < 3; ++c)
          p[c] = static_cast<uint8_t>(out[c] * a + p[c] * (1 - a) + 0.5f);
      }
    }
  }

  if (look.corner > 0) { /* round the white plate's corners, 4x4 samples */
    const float r = static_cast<float>(look.corner);
    for (int y = 0; y < px; ++y) {
      for (int x = 0; x < px; ++x) {
        const float cx = x < r ? r : x >= px - r ? px - r : -1.0f;
        const float cy = y < r ? r : y >= px - r ? px - r : -1.0f;
        if (cx < 0 || cy < 0)
          continue;
        int in = 0;
        for (int j = 0; j < kSub; ++j)
          for (int i = 0; i < kSub; ++i) {
            const float dx = x + (i + 0.5f) / kSub - cx, dy = y + (j + 0.5f) / kSub - cy;
            in += dx * dx + dy * dy <= r * r;
          }
        rgba[(static_cast<size_t>(y) * px + x) * 4 + 3] =
            static_cast<uint8_t>(255 * in / (kSub * kSub));
      }
    }
  }

  std::vector<uint8_t> png = Png::Encode(px, px, rgba);
  if (side && !png.empty())
    *side = px;
  return png;
}

} // namespace

std::vector<uint8_t> connect_qr_png(const std::string &text, int module_px,
                                    int *side) {
  if (module_px < 1) {
    if (side)
      *side = 0;
    return {};
  }
  return draw_qr(text, module_px, QrLook{}, side);
}

std::vector<uint8_t> connect_qr_png(const std::string &text, const QrLook &look,
                                    int *side) {
  return draw_qr(text, 0, look, side);
}

uint32_t connect_qr_ink(uint32_t rgb) {
  float c[3] = {((rgb >> 16) & 0xff) / 255.0f, ((rgb >> 8) & 0xff) / 255.0f,
                (rgb & 0xff) / 255.0f};
  const auto luminance = [&] {
    float l = 0;
    const float w[3] = {0.2126f, 0.7152f, 0.0722f};
    for (int i = 0; i < 3; ++i) {
      const float v = c[i] <= 0.04045f ? c[i] / 12.92f
                                       : std::pow((c[i] + 0.055f) / 1.055f, 2.4f);
      l += w[i] * v;
    }
    return l;
  };
  for (int i = 0; i < 40 && luminance() > 0.3f; ++i)
    for (float &v : c)
      v *= 0.92f;
  return static_cast<uint32_t>(std::lround(c[0] * 255)) << 16 |
         static_cast<uint32_t>(std::lround(c[1] * 255)) << 8 |
         static_cast<uint32_t>(std::lround(c[2] * 255));
}
