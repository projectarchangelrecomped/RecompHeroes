// Otros > Modificadores > After-image: its page and that of the look. In debugHeroes, also one for each team, whose
// tabs are its characters (L1 / R1 go from one to another). Included by pc_menu.cpp, before build().

struct Team {
  const char* name;
  int characters[3];  // Speed, Fly and Power: the game's own numbers
};
constexpr Team kTeams[] = {
    {"Team Sonic", {0, 2, 1}}, {"Team Dark", {3, 5, 4}}, {"Team Rose", {6, 8, 7}}, {"Team Chaotix", {9, 11, 10}}};
constexpr int kTeamCount = static_cast<int>(sizeof(kTeams) / sizeof(kTeams[0]));
struct Character {
  const char* name;
  const char* word;
};
constexpr Character kCharacters[] = {
    {"Sonic", "chr_sonic"}, {"Knuckles", "chr_knuckles"}, {"Tails", "chr_tails"},   {"Shadow", "chr_shadow"},
    {"Omega", "chr_omega"}, {"Rouge", "chr_rouge"},       {"Amy", "chr_amy"},       {"Big", "chr_big"},
    {"Cream", "chr_cream"}, {"Espio", "chr_espio"},       {"Vector", "chr_vector"}, {"Charmy", "chr_charmy"}};

// The picture of a character that the game shows in the stages, from the disc.
std::string face_name(int team, int member) { return "face_" + std::to_string(team) + std::to_string(member); }

Opt choice(int* value, const char* label, const char* about, std::vector<const char*> names) {
  return {label, about, Kind::Choice, [value] { return *value; }, [value](int v) { *value = v; }, std::move(names), 0, 0, 1};
}

Opt slider(int* value, const char* label, const char* about, int lowest, int highest, int step, const char* unit) {
  Opt o{label, about, Kind::Slider, [value] { return *value; }, [value](int v) { *value = v; }, {}, lowest, highest, step};
  o.unit = unit;
  return o;
}

Opt opens_after_images(const char* label, const char* about, int page) {
  return {label, about, Kind::Button, [] { return 0; }, [](int) {}, {}, kAfterImagesButton + page, 0, 1};
}

std::vector<Opt> after_image_rows(const AuroraAfterImages& a) {
  std::vector<Opt> rows;
  rows.push_back(choice(a.type, T("Tipo"), T("Sigue: las siluetas van detrás del personaje. Estática: cada una se queda donde se dejó y se desvanece."),
                        {T("Sigue"), T("Estática")}));
  rows.push_back(choice(a.glow, T("Brillo"), T("Sí: las siluetas brillan como la bola del salto. No: color plano y transparente."),
                        {T("No"), T("Sí")}));
  rows.push_back(opens_after_images(T("Configurar After-image"),
                                    T("Cuántas siluetas, cada cuánto, lo que duran, lo que se ven y su color. Con brillo y sin brillo se guardan por separado."),
                                    kLookPage));
  for (int i = 0; i < a.move_count; ++i) {
    const AuroraAfterImageMove move = a.move(i);
    rows.push_back(choice(move.on, T(move.name), T(move.about), {T("No"), T("Sí")}));
  }
  for (int t = 0; a.move_of != nullptr && t < kTeamCount; ++t) {
    rows.push_back(opens_after_images(kTeams[t].name, T("Qué movimientos de cada personaje dejan siluetas."), kFirstTeam + t));
    rows.back().team = t;
  }
  return rows;
}

std::vector<Opt> look_rows(const AuroraAfterImageLook& l, bool glows) {
  std::vector<Opt> rows;
  rows.push_back(choice(l.own_colour, T("Color"), T("El de cada personaje es el de su bola de salto. Propio: el mismo para todos, el que elijas."),
                        {T("El del personaje"), T("Propio")}));
  if (*l.own_colour != 0) {
    rows.back().tint = IM_COL32(l.rgb[0], l.rgb[1], l.rgb[2], 255);
    constexpr const char* kNames[] = {"Rojo", "Verde", "Azul"};
    constexpr ImU32 kTints[] = {IM_COL32(255, 70, 70, 255), IM_COL32(80, 220, 80, 255), IM_COL32(80, 140, 255, 255)};
    for (int i = 0; i < 3; ++i) {
      rows.push_back(slider(&l.rgb[i], T(kNames[i]), T("Cuánto hay de este color en las siluetas, de 0 a 255."), 0, 255, 5, ""));
      rows.back().tint = kTints[i];
    }
  }
  const std::vector<Opt> rest = {
      slider(l.newest, glows ? T("Brillo de la más nueva") : T("Opacidad de la más nueva"),
             T("La silueta más reciente, la que está más cerca del personaje."), 0, 100, 5, " %"),
      slider(l.oldest, glows ? T("Brillo de la más antigua") : T("Opacidad de la más antigua"),
             T("La última de las que siguen al personaje. Las estáticas siempre se desvanecen del todo."), 0, 100, 5, " %"),
      slider(l.copies, T("Siluetas"), T("Cuántas siguen al personaje. Las estáticas dependen del tiempo y de la separación."), 1, 15,
             1, ""),
      slider(l.frames_apart, T("Fotogramas entre siluetas"),
             T("Separación entre una y la siguiente. Hay 60 fotogramas por segundo. Estática: deja una cada tantos fotogramas."), 1, 30, 1,
             ""),
      slider(l.whole_at, T("Fundido cerca del personaje"),
             T("Distancia a la que una silueta se ve entera: más cerca, se vuelve transparente. 0: nunca."), 0, 20, 1, ""),
      slider(l.fade_ms, T("Tiempo en desvanecerse"), T("Solo las estáticas: lo que tarda cada una en desaparecer poco a poco."), 50,
             3000, 50, " ms"),
  };
  rows.insert(rows.end(), rest.begin(), rest.end());
  return rows;
}

std::vector<Category> team_tabs(const AuroraAfterImages& a, int team) {
  std::vector<Category> tabs;
  for (int member = 0; member < 3; ++member) {
    const int who = kTeams[team].characters[member];
    Category tab{kCharacters[who].name, kCharacters[who].word, {}, face_name(team, member)};
    for (int i = 0; i < a.count_of(who); ++i) {
      const AuroraAfterImageMove move = a.move_of(who, i);
      const char* about = move.about[0] != '\0' ? move.about
                                                     : "Activa: este movimiento deja siluetas. Como arriba: usa lo elegido en la página de After-image.";
      Opt row{T(move.name), T(about), Kind::Move, [] { return 0; }, [](int) {}};
      row.cells.push_back(choice(move.on, nullptr, nullptr, {T("No"), T("Sí")}));
      row.cells.push_back(choice(move.type, nullptr, nullptr, {T("Como arriba"), T("Sigue"), T("Estática")}));
      row.cells.push_back(choice(move.glow, nullptr, nullptr, {T("Como arriba"), T("No"), T("Sí")}));
      tab.opts.push_back(std::move(row));
      if (move.min_speed != nullptr)
        tab.opts.push_back(slider(move.min_speed, T("Velocidad mínima"),
                                  T("Solo deja siluetas si corre al menos a esta velocidad."), 0, 100, 5, " %"));
    }
    tabs.push_back(std::move(tab));
  }
  return tabs;
}
