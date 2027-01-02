// In-stage pause menu progress panel using authentic Sonic Heroes disc assets.
// Included inside the anonymous namespace of pc_menu.cpp after image()/text()/text_w()/mid_off()/rgba().

std::mutex g_pauseInfoMutex;
AuroraPauseInfo g_pauseInfo{};
std::atomic<bool> g_pauseInfoVisible{false};

void set_pause_info(const AuroraPauseInfo* info) {
  if (info == nullptr) {
    g_pauseInfoVisible.store(false, std::memory_order_relaxed);
    return;
  }
  std::lock_guard lk{g_pauseInfoMutex};
  g_pauseInfo = *info;
  g_pauseInfoVisible.store(info->visible, std::memory_order_relaxed);
}

const char* pause_stage_name(int32_t id) {
  switch (id) {
  case 1: return "Test Level";
  case 2: return "Seaside Hill";
  case 3: return "Ocean Palace";
  case 4: return "Grand Metropolis";
  case 5: return "Power Plant";
  case 6: return "Casino Park";
  case 7: return "Bingo Highway";
  case 8: return "Rail Canyon";
  case 9: return "Bullet Station";
  case 10: return "Frog Forest";
  case 11: return "Lost Jungle";
  case 12: return "Hang Castle";
  case 13: return "Mystic Mansion";
  case 14: return "Egg Fleet";
  case 15: return "Final Fortress";
  case 16: return "Egg Hawk";
  case 17: return "Team Battle 1";
  case 18: return "Robot Carnival";
  case 19: return "Egg Albatross";
  case 20: return "Team Battle 2";
  case 21: return "Robot Storm";
  case 22: return "Egg Emperor";
  case 23: return "Metal Madness";
  case 24: return "Metal Overlord";
  case 25: return "Sea Gate";
  case 40: case 41: case 42: case 43: case 44: case 45: case 46: return "Bonus Stage";
  case 80: case 81: case 82: case 83: case 84: case 85: case 86: return "Emerald Challenge";
  default: return "Stage";
  }
}

void pause_format_commas(int32_t v, char* buf, size_t n) {
  char raw[32];
  std::snprintf(raw, sizeof(raw), "%d", v < 0 ? 0 : v);
  const size_t len = std::strlen(raw);
  size_t pos = 0;
  for (size_t i = 0; i < len && pos + 1 < n; ++i) {
    if (i > 0 && (len - i) % 3 == 0 && pos + 1 < n)
      buf[pos++] = ',';
    buf[pos++] = raw[i];
  }
  buf[pos] = '\0';
}

const char* pause_team_name(int32_t team_id) {
  switch (team_id) {
  case 0: return "TEAM SONIC";
  case 1: return "TEAM DARK";
  case 2: return "TEAM ROSE";
  case 3: return "TEAM CHAOTIX";
  default: return nullptr;
  }
}

ImU32 pause_team_color(int32_t team_id) {
  switch (team_id) {
  case 0: return IM_COL32(220, 244, 255, 255);  // Sonic
  case 1: return IM_COL32(255, 118, 118, 255);  // Dark
  case 2: return IM_COL32(255, 156, 214, 255);  // Rose
  case 3: return IM_COL32(124, 255, 162, 255);  // Chaotix
  default: return IM_COL32(236, 246, 255, 255);
  }
}

const char* pause_rank_tex(int32_t rank) {
  switch (rank) {
  case 5: return "res4_025";  // A (Red)
  case 4: return "res4_027";  // B (Orange)
  case 3: return "res4_029";  // C (Yellow)
  case 2: return "res4_031";  // D (Green)
  case 1: return "res4_033";  // E (Blue)
  default: return nullptr;
  }
}

ImU32 pause_sample_px(const Tex& tt, int x, int y, float a) {
  const uint8_t* q = tt.rgba + (static_cast<size_t>(y) * static_cast<size_t>(tt.w) + static_cast<size_t>(x)) * 4u;
  return rgba(q[0], q[1], q[2], a * static_cast<float>(q[3]) / 255.f);
}

// Draws the Stage Results box frame using native result_005 (border rows) and result_007 (fill).
float draw_results_frame(ImDrawList* dl, float X0, float Y0, float X1, float Y1, float rowPx, const Tex& ln,
                         const Tex& fl) {
  float borderIn = 6.f * rowPx;
  if (ln.state == 2 && ln.rgba != nullptr && ln.w > 0 && ln.h > 0) {
    const int lnH = static_cast<int>(ln.h);
    const int lnX = static_cast<int>(ln.w) / 2;
    int lnIn = lnH - 1;
    while (lnIn > 0 && ln.rgba[(static_cast<size_t>(lnIn) * static_cast<size_t>(ln.w) + static_cast<size_t>(lnX)) * 4u + 3u] == 0)
      --lnIn;
    borderIn = std::round(static_cast<float>(lnIn + 1) * rowPx);
  }

  // Translucent dark-blue interior fill from result_007 (fallback while loading).
  const ImU32 fillCol = (fl.state == 2 && fl.rgba != nullptr && fl.w > 0 && fl.h > 0)
                            ? pause_sample_px(fl, static_cast<int>(fl.w) / 2, static_cast<int>(fl.h) / 2, 0.88f)
                            : IM_COL32(8, 22, 68, 224);
  if (X1 - borderIn > X0 + borderIn && Y1 - borderIn > Y0 + borderIn)
    dl->AddRectFilled(ImVec2(X0 + borderIn, Y0 + borderIn), ImVec2(X1 - borderIn, Y1 - borderIn), fillCol);

  // Subtle drop shadow behind outer edge.
  dl->AddRect(ImVec2(X0 + 1.f, Y0 + 1.f), ImVec2(X1 + 1.f, Y1 + 1.f), IM_COL32(0, 0, 12, 95), 0.f, 0, 2.f);

  if (ln.state == 2 && ln.rgba != nullptr && ln.w > 0 && ln.h > 0) {
    const int lnH = static_cast<int>(ln.h);
    const int lnX = static_cast<int>(ln.w) / 2;
    auto ring = [&](int r) { return std::round(static_cast<float>(r) * rowPx); };
    auto rect = [&](float x0, float y0, float x1, float y1, ImU32 c) {
      if (x1 > x0 && y1 > y0)
        dl->AddRectFilled(ImVec2(x0, y0), ImVec2(x1, y1), c);
    };
    for (int r = 0; r < lnH; ++r) {
      const ImU32 c = pause_sample_px(ln, lnX, r, 1.f);
      const float a0 = ring(r), a1 = ring(r + 1);
      if (a1 <= a0)
        continue;
      rect(X0 + a0, Y0 + a0, X1 - a0, Y0 + a1, c);  // top
      rect(X0 + a0, Y1 - a1, X1 - a0, Y1 - a0, c);  // bottom
      rect(X0 + a0, Y0 + a1, X0 + a1, Y1 - a1, c);  // left
      rect(X1 - a1, Y0 + a1, X1 - a0, Y1 - a1, c);  // right
    }
  } else {
    dl->AddRect(ImVec2(X0, Y0), ImVec2(X1, Y1), IM_COL32(16, 162, 249, 235), 0.f, 0, std::max(1.5f, rowPx * 3.f));
  }
  return borderIn;
}

void pause_info_frame(ImDrawList* dl, const AuroraRecompMenu& m, ImVec2 ds) {
  if (!g_pauseInfoVisible.load(std::memory_order_relaxed))
    return;
  if (dl == nullptr || ds.x < 320.f || ds.y < 240.f)
    return;
  AuroraPauseInfo info{};
  {
    std::lock_guard lk{g_pauseInfoMutex};
    info = g_pauseInfo;
  }
  if (!info.visible)
    return;

  // Respect 4:3 game picture bounds when aspect == 0 (never draw over black sidebars).
  const float pw = (m.aspect != nullptr && *m.aspect == 0) ? std::min(ds.x, ds.y * 4.f / 3.f) : ds.x;
  const float rightEdge = (ds.x + pw) * 0.5f;

  // Request all disc assets (async cached; guarded before draw).
  const Tex& lnTex = image("res_005");
  const Tex& flTex = image("res_007");
  const Tex& rkBoxTex = image("res4_023");
  const Tex& rkATex = image("res4_025");
  const Tex& emEmptyTex = image("chal_eme_001");
  const Tex& embTex = image("chal_S_stg_sel_008");
  const Tex& barFrameTex = image("hud_sfa_003");
  const Tex& barCapTex = image("hud_sfa_005");
  const Tex& barBlueTex = image("hud_sfa_007");
  const Tex& barGoldTex = image("hud_sfa_019");

  static constexpr const char* kEmeraldTex[7] = {
      "chal_eme_003", "chal_eme_005", "chal_eme_007", "chal_eme_009",
      "chal_eme_011", "chal_eme_013", "chal_eme_015",
  };
  const Tex* emTex[7];
  for (int i = 0; i < 7; ++i)
    emTex[i] = &image(kEmeraldTex[i]);
  const char* bestRkName = pause_rank_tex(info.best_rank);
  const Tex* bestRkTex = bestRkName != nullptr ? &image(bestRkName) : nullptr;

  const float sc = std::clamp(ds.y / 720.f, 0.65f, 2.5f);
  const float rowPx = std::max(0.75f, 0.95f * sc);
  const float margin = 20.f * sc;
  const float padX = 14.f * sc;
  const float padY = 12.f * sc;
  const float panelW = 328.f * sc;

  const float kTitle = 0.90f * sc;
  const float kSub = 0.60f * sc;
  const float kLabel = 0.72f * sc;
  const float kValue = 0.78f * sc;

  const bool hasTarget = info.target_kind == 1 || info.target_kind == 2;
  const float headerH = 56.f * sc;
  const float targetH = hasTarget ? 40.f * sc : 0.f;
  const float divH = 12.f * sc;
  const float emLabelH = 20.f * sc;
  const float emW = 30.f * sc;
  const float emH = emW * 38.f / 50.f;
  const float emRowH = emH + 8.f * sc;
  const float footerH = 24.f * sc;

  const float borderEst = 7.f * rowPx;
  const float panelH = std::round(borderEst * 2.f + padY * 2.f + headerH + targetH + divH + emLabelH + emRowH + footerH);
  const float X1 = std::round(rightEdge - margin);
  const float X0 = std::round(X1 - panelW);
  const float Y1 = std::round(ds.y - margin);
  const float Y0 = std::round(Y1 - panelH);

  // Stage Results box frame + translucent fill.
  const float borderIn = draw_results_frame(dl, X0, Y0, X1, Y1, rowPx, lnTex, flTex);

  const float innerX0 = X0 + borderIn;
  const float innerX1 = X1 - borderIn;
  const float innerY0 = Y0 + borderIn;

  const float xL = innerX0 + padX;
  const float xR = innerX1 - padX;
  const float innerW = xR - xL;
  float y = innerY0 + padY;

  const ImU32 colGold = IM_COL32(255, 226, 72, 255);
  const ImU32 colWhite = IM_COL32(246, 250, 255, 255);
  const ImU32 colMuted = IM_COL32(182, 206, 240, 240);
  const ImU32 colPace = IM_COL32(104, 240, 148, 255);
  const ImU32 colLate = IM_COL32(255, 112, 112, 255);

  // 1. Header Row: Stage name + mode/difficulty + team name (left), Saved Best Rank box + sprite (right).
  const float boxSz = std::round(42.f * sc);
  const float rbY = std::round(y + (headerH - boxSz) * 0.5f);
  const ImVec2 rb0(xR - boxSz, rbY);
  const ImVec2 rb1(xR, rbY + boxSz);
  const float stageMaxW = (rb0.x - 10.f * sc) - xL;
  const char* stageName = pause_stage_name(info.stage_id);
  float titleK = kTitle;
  const float rawTitleW = text_w(stageName, titleK);
  if (rawTitleW > stageMaxW && rawTitleW > 1.f)
    titleK *= stageMaxW / rawTitleW;
  text(dl, ImVec2(xL, y + 10.f * sc - mid_off(titleK)), titleK, colGold, stageName);

  const char* modeTxt = nullptr;
  ImU32 modeCol = colMuted;
  if (info.mission == 2) {
    modeTxt = "SUPER HARD";
    modeCol = IM_COL32(255, 180, 92, 255);
  } else if (info.is_story) {
    modeTxt = "STORY";
    modeCol = IM_COL32(236, 246, 255, 255);
  } else if (info.mission == 1) {
    modeTxt = "CHALLENGE - EXTRA";
    modeCol = IM_COL32(255, 156, 214, 255);
  } else {
    modeTxt = "CHALLENGE - NORMAL";
  }
  text(dl, ImVec2(xL, y + 27.f * sc - mid_off(kSub)), kSub, modeCol, modeTxt);

  if (const char* teamTxt = pause_team_name(info.team_id); teamTxt != nullptr)
    text(dl, ImVec2(xL, y + 43.f * sc - mid_off(kSub)), kSub, pause_team_color(info.team_id), teamTxt);

  if (info.best_rank >= 0) {
    if (rkBoxTex.state == 2 && rkBoxTex.id != 0)
      dl->AddImage(rkBoxTex.id, rb0, rb1);
    else
      dl->AddRectFilled(rb0, rb1, IM_COL32(10, 16, 40, 230));
    if (bestRkTex != nullptr && bestRkTex->state == 2 && bestRkTex->id != 0) {
      const float rPad = std::round(7.f * sc);
      dl->AddImage(bestRkTex->id, ImVec2(rb0.x + rPad, rb0.y + rPad), ImVec2(rb1.x - rPad, rb1.y - rPad));
    } else if (info.best_rank == 0) {
      const float dw = text_w("-", kTitle);
      text(dl, ImVec2((rb0.x + rb1.x - dw) * 0.5f, (rb0.y + rb1.y) * 0.5f - mid_off(kTitle)), kTitle, colMuted, "-");
    }
  }
  y += headerH;

  // 2. A-Rank Target Row (score or time) with authentic Sonic Heroes gauge bar.
  if (hasTarget) {
    const float iconSz = std::round(16.f * sc);
    const bool isScore = info.target_kind == 1;
    const char* lbl = T(isScore ? "Rango A" : "Tiempo Rango A");
    float tx = xL;
    if (rkATex.state == 2 && rkATex.id != 0) {
      dl->AddImage(rkATex.id, ImVec2(tx, y + 1.f * sc), ImVec2(tx + iconSz, y + 1.f * sc + iconSz));
      tx += iconSz + 5.f * sc;
    }
    text(dl, ImVec2(tx, y + 9.f * sc - mid_off(kLabel)), kLabel, colMuted, lbl);

    float frac = 0.f;
    bool useAltFill = false;
    ImU32 altTint = IM_COL32(255, 255, 255, 255);
    if (isScore) {
      char sCur[32], sTgt[32], line[80];
      pause_format_commas(info.score, sCur, sizeof(sCur));
      pause_format_commas(info.target_score, sTgt, sizeof(sTgt));
      std::snprintf(line, sizeof(line), "%s / %s", sCur, sTgt);
      const bool met = info.score >= info.target_score;
      const float vw = text_w(line, kLabel);
      text(dl, ImVec2(xR - vw, y + 9.f * sc - mid_off(kLabel)), kLabel, met ? colGold : colWhite, line);
      frac = info.target_score > 0 ? std::clamp(float(info.score) / float(info.target_score), 0.f, 1.f) : 0.f;
      if (met)
        useAltFill = true;
    } else {
      const int curSec = info.time_min * 60 + info.time_sec;
      const int tgtSec = info.target_time_min * 60 + info.target_time_sec;
      const bool onPace = curSec <= tgtSec;
      char line[64];
      std::snprintf(line, sizeof(line), "%02d:%02d / %02d:%02d", info.time_min, info.time_sec,
                    info.target_time_min, info.target_time_sec);
      const float vw = text_w(line, kLabel);
      text(dl, ImVec2(xR - vw, y + 9.f * sc - mid_off(kLabel)), kLabel, onPace ? colPace : colLate, line);
      frac = tgtSec > 0 ? std::clamp(float(curSec) / float(tgtSec), 0.f, 1.f) : 0.f;
      if (!onPace) {
        useAltFill = true;
        altTint = IM_COL32(255, 85, 85, 255);
      }
    }

    const float barH = std::round(16.f * sc);
    const float by0 = std::round(y + 21.f * sc);
    const float by1 = by0 + barH;

    // 1. Draw sfa_003 FIRST (opaque capsule backing), 3-sliced so end caps stay circular.
    if (barFrameTex.state == 2 && barFrameTex.id != 0) {
      dl->AddImage(barFrameTex.id, ImVec2(xL, by0), ImVec2(xL + barH, by1), ImVec2(0.f, 0.f), ImVec2(16.f / 128.f, 1.f));
      dl->AddImage(barFrameTex.id, ImVec2(xL + barH, by0), ImVec2(xR - barH, by1), ImVec2(16.f / 128.f, 0.f),
                   ImVec2(112.f / 128.f, 1.f));
      dl->AddImage(barFrameTex.id, ImVec2(xR - barH, by0), ImVec2(xR, by1), ImVec2(112.f / 128.f, 0.f), ImVec2(1.f, 1.f));
    } else {
      dl->AddRectFilled(ImVec2(xL, by0), ImVec2(xR, by1), IM_COL32(82, 98, 131, 255), barH * 0.5f);
    }

    // 2. Exact interior trough inside sfa_003 (x=10..117 in 16px caps, y=4..12 vertically).
    const float inX0 = xL + barH * (10.f / 16.f);
    const float inX1 = xR - barH * (11.f / 16.f);
    const float inY0 = by0 + barH * (4.f / 16.f);
    const float inY1 = by0 + barH * (12.f / 16.f);
    const float inH = inY1 - inY0;

    // 3. Draw fill ON TOP of sfa_003.
    if (frac > 0.f) {
      const float fillW = (inX1 - inX0) * frac;
      const float fx0 = inX0;
      const float fx1 = inX0 + fillW;
      if (!useAltFill) {
        const float capW = std::min(inH * 0.5f, fillW * 0.5f);
        if (barCapTex.state == 2 && barCapTex.id != 0) {
          dl->AddImage(barCapTex.id, ImVec2(fx0, inY0), ImVec2(fx0 + capW, inY1), ImVec2(0.f, 0.f), ImVec2(0.5f, 1.f));
          dl->AddImage(barCapTex.id, ImVec2(fx1 - capW, inY0), ImVec2(fx1, inY1), ImVec2(0.5f, 0.f), ImVec2(1.f, 1.f));
        }
        if (fx1 - capW > fx0 + capW) {
          if (barBlueTex.state == 2 && barBlueTex.id != 0)
            dl->AddImage(barBlueTex.id, ImVec2(fx0 + capW, inY0), ImVec2(fx1 - capW, inY1), ImVec2(0.f, 0.f),
                         ImVec2(1.f, 1.f));
          else
            dl->AddRectFilled(ImVec2(fx0 + capW, inY0), ImVec2(fx1 - capW, inY1), IM_COL32(35, 199, 241, 255));
        }
      } else {
        const float fy0 = inY0 + 1.f;
        const float fy1 = inY1 - 1.f;
        if (barGoldTex.state == 2 && barGoldTex.id != 0)
          dl->AddImage(barGoldTex.id, ImVec2(fx0, fy0), ImVec2(fx1, fy1), ImVec2(0.04f, 2.f / 16.f),
                       ImVec2(0.04f + 0.92f * frac, 13.f / 16.f), altTint);
        else
          dl->AddRectFilled(ImVec2(fx0, fy0), ImVec2(fx1, fy1),
                            altTint == IM_COL32(255, 255, 255, 255) ? colGold : colLate);
      }
    }
    y += targetH;
  }

  // 3. Divider using native result_005 glowing blue strip.
  const float divY = std::round(y + 4.f * sc);
  if (lnTex.state == 2 && lnTex.id != 0)
    dl->AddImage(lnTex.id, ImVec2(xL, divY), ImVec2(xR, divY + std::round(4.f * sc)));
  else
    dl->AddLine(ImVec2(xL, divY + 2.f * sc), ImVec2(xR, divY + 2.f * sc), IM_COL32(16, 162, 249, 170), 1.f * sc);
  y += divH;

  // 4. Chaos Emeralds label + count + 7 real disc emerald sprites.
  int emCount = 0;
  for (int i = 0; i < 7; ++i)
    if ((info.emeralds_mask & (1u << i)) != 0)
      ++emCount;

  text(dl, ImVec2(xL, y + 9.f * sc - mid_off(kLabel)), kLabel, colMuted, T("Esmeraldas del Caos"));
  char emTxt[24];
  std::snprintf(emTxt, sizeof(emTxt), "%d / 7", emCount);
  const float emTw = text_w(emTxt, kValue);
  text(dl, ImVec2(xR - emTw, y + 9.f * sc - mid_off(kValue)), kValue, emCount == 7 ? colGold : colWhite, emTxt);
  y += emLabelH;

  const float step = (innerW - emW) / 6.f;
  for (int i = 0; i < 7; ++i) {
    const bool got = (info.emeralds_mask & (1u << i)) != 0;
    const Tex* t = got ? emTex[i] : &emEmptyTex;
    const float ex0 = std::round(xL + float(i) * step);
    const float ey0 = std::round(y + 2.f * sc);
    if (t->state == 2 && t->id != 0) {
      dl->AddImage(t->id, ImVec2(ex0, ey0), ImVec2(ex0 + emW, ey0 + emH));
    } else {
      const ImU32 fallbackCol = got ? IM_COL32(64, 224, 140, 220) : IM_COL32(72, 86, 118, 160);
      dl->AddCircleFilled(ImVec2(ex0 + emW * 0.5f, ey0 + emH * 0.5f), emH * 0.32f, fallbackCol);
    }
  }
  y += emRowH;

  // 5. Totals Footer Row: Winged Sonic Emblem + count (left), Rank A + count (right).
  const float embH = std::round(20.f * sc);
  const float embW = std::round(embH * 82.f / 58.f);
  const float fMidY = y + footerH * 0.5f;
  char embTxt[32], arTxt[32];
  std::snprintf(embTxt, sizeof(embTxt), "%d / 120", info.emblems);
  std::snprintf(arTxt, sizeof(arTxt), "%d / 141", info.a_ranks);

  float fx = xL;
  if (embTex.state == 2 && embTex.id != 0) {
    dl->AddImage(embTex.id, ImVec2(fx, std::round(fMidY - embH * 0.5f)),
                 ImVec2(fx + embW, std::round(fMidY + embH * 0.5f)));
    fx += embW + 6.f * sc;
  }
  text(dl, ImVec2(fx, fMidY - mid_off(kValue)), kValue, info.emblems >= 120 ? colGold : colWhite, embTxt);

  const float aIconSz = std::round(18.f * sc);
  const float arTw = text_w(arTxt, kValue);
  const float arTextX = xR - arTw;
  if (rkATex.state == 2 && rkATex.id != 0) {
    const float ax0 = std::round(arTextX - aIconSz - 6.f * sc);
    dl->AddImage(rkATex.id, ImVec2(ax0, std::round(fMidY - aIconSz * 0.5f)),
                 ImVec2(ax0 + aIconSz, std::round(fMidY + aIconSz * 0.5f)));
  }
  text(dl, ImVec2(arTextX, fMidY - mid_off(kValue)), kValue, info.a_ranks >= 141 ? colGold : colWhite, arTxt);
}
