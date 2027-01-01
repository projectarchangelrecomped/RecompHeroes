// The live view of the After-image pages and the colour picker. Included by pc_menu.cpp, after Layout.

// ---- The live view (runtime afterimage_viewer.cpp) ----
// The game draws the character in that part of its own picture; here only what goes there outside the stages.
struct LiveView {
  bool shown = false;
  float empty = 0.f;  // how opaque the silhouette is
  ImVec2 a, b;  // on screen, in whole pixels
};
LiveView after_image_view(const AuroraRecompMenu& m, const Layout& L, const Category& page, double now) {
  static double s_busy = 0.0;  // the last time with a character, or without this view
  LiveView v;
  if (L.view1.x <= L.view0.x || g_closing || now - g_openTime < 0.3) {
    s_busy = now;
    return v;
  }
  const auto pixel = [&](ImVec2 p) { return ImVec2(std::floor(L.o.x + p.x * L.s), std::floor(L.o.y + p.y * L.s)); };
  v.a = pixel(L.view0), v.b = pixel(L.view1);
  int character = -1, move = -1, type = *m.after_images->type;  // the Speed one of the stage, running
  if (g_afterImages >= kFirstTeam)
    character = kTeams[g_afterImages - kFirstTeam].characters[g_cat];
  if (g_afterImages >= kLookPage && g_afterImages < kFirstTeam)
    type = look_type();
  for (int i = 0; i <= g_row; ++i)  // the one of the row
    move += page.opts[i].kind == Kind::Move;
  const ImVec2 size(L.pic1.x - L.pic0.x, L.pic1.y - L.pic0.y);
  v.shown = m.after_images->view(character, move, type, (v.a.x - L.pic0.x) / size.x, (v.a.y - L.pic0.y) / size.y,
                                 (v.b.x - L.pic0.x) / size.x, (v.b.y - L.pic0.y) / size.y,
                                 (v.b.x - v.a.x) / (v.b.y - v.a.y)) != 0;
  if (v.shown)
    s_busy = now;
  v.empty = clamp01(float(now - s_busy - 0.1) / 0.15f);  // the game takes a frame to answer
  return v;
}

// Outside the stages: a silhouette instead of the character.
void draw_no_view(ImDrawList* dl, const LiveView& v, const Layout& L, float a) {
  if (v.empty == 0.f)
    return;
  const Tex& sonic = image("no_preview");
  if (sonic.state != 2)
    return;
  dl->AddRectFilled(v.a, v.b, rgba(12, 12, 16, a));  // not quite black: the silhouette is
  const float line = std::max(1.f, std::round(3.f * L.s));
  for (float y = v.a.y; y < v.b.y; y += line * 2.f)  // scan lines
    dl->AddRectFilled(ImVec2(v.a.x, y), ImVec2(v.b.x, std::min(y + line, v.b.y)), rgba(32, 33, 42, a));
  const float wide = v.b.x - v.a.x, k = 1.9f * L.s, gap = 30.f * L.s;
  const ImVec2 size(wide * 0.86f, wide * 0.86f * sonic.h / sonic.w);
  const std::vector<std::string> lines = wrap(T("Vista previa solo en partida"), k, wide - 40.f * L.s);
  const ImVec2 at((v.a.x + v.b.x - size.x) * 0.5f, (v.a.y + v.b.y - size.y - gap - lines.size() * line_h(k)) * 0.5f);
  dl->AddImage(sonic.id, at, at + size, ImVec2(0, 0), ImVec2(1, 1), rgba(255, 255, 255, a));
  float y = at.y + size.y + gap;
  for (const std::string& line : lines) {
    text(dl, ImVec2((v.a.x + v.b.x - text_w(line.c_str(), k)) * 0.5f, y), k, rgba(255, 255, 255, a), line.c_str());
    y += line_h(k);
  }
}

// ---- The colour picker: a square and two bars, one for each tab of its page ----
class ColourPicker {
public:
  enum Part { kSquare, kHue, kStrength, kParts, kNone };

  // The arrows of the controller or the keyboard move the part of the open tab: slowly at first, to be exact.
  bool keys(const AuroraAfterImageLook& a, Part part, float dt) {
    const float x = float(down({ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow, ImGuiKey_D})) -
                    float(down({ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow, ImGuiKey_A}));
    const float y = float(down({ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown, ImGuiKey_DownArrow, ImGuiKey_S})) -
                    float(down({ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp, ImGuiKey_UpArrow, ImGuiKey_W}));
    held_ = x != 0.f || y != 0.f ? held_ + dt : 0.f;
    if (held_ == 0.f)
      return false;
    read(a);
    const float step = dt * (held_ < 0.3f ? 0.15f : 0.6f);
    const ImVec2 at = place(part);
    set(a, part, ImVec2(clamp01(at.x + x * step), clamp01(at.y + y * step)));
    return true;
  }

  // Draws it, and moves what the mouse holds; `held`: that part, or kNone.
  Part draw(ImDrawList* dl, const Layout& L, const AuroraAfterImageLook& a, Part open, float alpha, ImVec2 mouse, bool click) {
    const float s = L.s;
    const auto P = [&](float x, float y) { return ImVec2(L.o.x + x * s, L.o.y + y * s); };
    const float x0 = L.nameX, x1 = L.sbX1;
    const ImVec2 box[kParts][2] = {{P(x0, 376.f), P(x1, 676.f)}, {P(x0, 704.f), P(x1, 748.f)}, {P(x0, 776.f), P(x1, 820.f)}};
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
      dragged_ = kNone;
    for (int i = 0; click && i < kParts; ++i)
      if (mouse.x >= box[i][0].x && mouse.x <= box[i][1].x && mouse.y >= box[i][0].y && mouse.y <= box[i][1].y)
        dragged_ = Part(i);
    read(a);
    if (dragged_ != kNone) {
      const ImVec2 *b = box[dragged_], size = {b[1].x - b[0].x, b[1].y - b[0].y};
      set(a, dragged_, ImVec2(clamp01((mouse.x - b[0].x) / size.x), clamp01((mouse.y - b[0].y) / size.y)));
      open = dragged_;
    }

    const auto rainbow = [&](float hue) {
      float r, g, b;
      ImGui::ColorConvertHSVtoRGB(hue, 1.f, 1.f, r, g, b);
      return rgba(int(r * 255.f), int(g * 255.f), int(b * 255.f), alpha);
    };
    const ImU32 pure = rainbow(hue_), white = rgba(255, 255, 255, alpha), black = rgba(0, 0, 0, alpha), clear = rgba(0, 0, 0, 0.f);
    const ImU32 colour = rgba(a.rgb[0], a.rgb[1], a.rgb[2], alpha), faint = rgba(a.rgb[0], a.rgb[1], a.rgb[2], 0.f);
    dl->AddRectFilledMultiColor(box[kSquare][0], box[kSquare][1], white, pure, pure, white);
    dl->AddRectFilledMultiColor(box[kSquare][0], box[kSquare][1], clear, clear, black, black);
    const float wide = (box[kHue][1].x - box[kHue][0].x) / 6.f;
    for (int i = 0; i < 6; ++i) {
      const float x = box[kHue][0].x + wide * i;
      dl->AddRectFilledMultiColor(ImVec2(x, box[kHue][0].y), ImVec2(x + wide, box[kHue][1].y), rainbow(i / 6.f),
                                  rainbow((i + 1) / 6.f), rainbow((i + 1) / 6.f), rainbow(i / 6.f));
    }
    const ImVec2 *strip = box[kStrength];
    const float cell = (strip[1].y - strip[0].y) * 0.5f;
    dl->AddRectFilled(strip[0], strip[1], rgba(120, 120, 130, alpha));
    for (int i = 0; strip[0].x + cell * i < strip[1].x; ++i) {
      const ImVec2 c(strip[0].x + cell * i, strip[0].y + cell * (i & 1));
      dl->AddRectFilled(c, ImVec2(std::min(c.x + cell, strip[1].x), c.y + cell), rgba(185, 185, 195, alpha));
    }
    dl->AddRectFilledMultiColor(strip[0], strip[1], faint, colour, colour, faint);

    for (int i = 0; i < kParts; ++i) {
      const ImVec2 *b = box[i], at = place(Part(i));
      if (i == open)
        dl->AddRect(b[0] + ImVec2(-7.f * s, -7.f * s), b[1] + ImVec2(7.f * s, 7.f * s), rgba(255, 205, 40, alpha), 0.f, 0, 4.f * s);
      const ImVec2 c(b[0].x + (b[1].x - b[0].x) * at.x, i == kSquare ? b[0].y + (b[1].y - b[0].y) * at.y : (b[0].y + b[1].y) * 0.5f);
      const ImVec2 half(13.f * s, (i == kSquare ? 13.f : 28.f) * s), rim(4.f * s, 4.f * s);
      dl->AddRectFilled(ImVec2(c.x - half.x - rim.x, c.y - half.y - rim.y), c + half + rim, white);
      dl->AddRectFilled(ImVec2(c.x - half.x, c.y - half.y), c + half, i == kHue ? pure : colour);
    }
    const float k = 1.5f * s;
    const std::string values = T("Rojo") + (" " + std::to_string(a.rgb[0])) + "    " + T("Verde") + " " + std::to_string(a.rgb[1]) +
                               "    " + T("Azul") + " " + std::to_string(a.rgb[2]) + "    " + T("Intensidad") + " " +
                               std::to_string(strength(a)) + " %";
    const float sample = 44.f * s, gap = 20.f * s;
    const ImVec2 left(P((x0 + x1) * 0.5f, 0.f).x - (sample + gap + text_w(values.c_str(), k)) * 0.5f, P(0.f, 866.f).y);
    dl->AddRectFilled(ImVec2(left.x, left.y - sample * 0.5f), left + ImVec2(sample, sample * 0.5f), colour);
    dl->AddRect(ImVec2(left.x, left.y - sample * 0.5f), left + ImVec2(sample, sample * 0.5f), white, 0.f, 0, 3.f * s);
    text(dl, ImVec2(left.x + sample + gap, left.y - mid_off(k)), k, white, values.c_str());
    return dragged_;
  }

private:
  static int& strength(const AuroraAfterImageLook& a) { return a.newest[*a.glow != 0]; }

  // From the settings, unless they are what it wrote: a grey has no hue, nor a black any saturation, and they would be lost.
  void read(const AuroraAfterImageLook& a) {
    if (!std::equal(rgb_, rgb_ + 3, a.rgb)) {
      ImGui::ColorConvertRGBtoHSV(a.rgb[0] / 255.f, a.rgb[1] / 255.f, a.rgb[2] / 255.f, hue_, saturation_, value_);
      std::copy(a.rgb, a.rgb + 3, rgb_);
    }
    if (int(strength_ * 100.f + 0.5f) != strength(a))
      strength_ = strength(a) / 100.f;
  }
  ImVec2 place(Part part) const {  // of its handle, 0 to 1
    return part == kSquare ? ImVec2(saturation_, 1.f - value_) : ImVec2(part == kHue ? hue_ : strength_, 0.f);
  }
  void set(const AuroraAfterImageLook& a, Part part, ImVec2 at) {
    if (part == kStrength) {
      strength_ = at.x;
      strength(a) = int(at.x * 100.f + 0.5f);
      return;
    }
    if (part == kSquare)
      saturation_ = at.x, value_ = 1.f - at.y;
    else
      hue_ = at.x;
    float c[3];
    ImGui::ColorConvertHSVtoRGB(hue_, saturation_, value_, c[0], c[1], c[2]);
    for (int i = 0; i < 3; ++i)
      rgb_[i] = a.rgb[i] = int(c[i] * 255.f + 0.5f);
    *a.own_colour = 1;
  }

  float hue_ = 0.f, saturation_ = 0.f, value_ = 0.f, strength_ = 0.f, held_ = 0.f;
  int rgb_[3] = {-1, -1, -1};
  Part dragged_ = kNone;
} g_picker;
