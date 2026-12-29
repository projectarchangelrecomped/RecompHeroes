// Otros > Modificadores > After-image: its page, that of the look and the one of the colour. In debugHeroes, also one for each team, whose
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

void add_move(std::vector<Opt>& rows, const AuroraAfterImageMove& move) {
  const char* about = move.about[0] != '\0' ? move.about
                                             : "Activa: este movimiento deja siluetas. Como arriba: usa lo elegido en la página de After-image.";
  Opt row{T(move.name), T(about), Kind::Move, [] { return 0; }, [](int) {}};
  row.cells.push_back(choice(move.on, nullptr, nullptr, {T("No"), T("Sí")}));
  row.cells.push_back(choice(move.type, nullptr, nullptr, {T("Como arriba"), T("Sigue"), T("Estática")}));
  if (move.glow != nullptr)
    row.cells.push_back(choice(move.glow, nullptr, nullptr, {T("Como arriba"), T("No"), T("Sí")}));
  rows.push_back(std::move(row));
  if (move.min_speed != nullptr)
    rows.push_back(slider(move.min_speed, T("Correr: velocidad mínima"), T("Al correr, solo deja siluetas desde esta velocidad. 100% es algo más que su velocidad máxima en llano."), 0,
                          100, 5, " %"));
}

std::vector<Opt> after_image_rows(const AuroraAfterImages& a) {
  std::vector<Opt> rows;
  rows.push_back(choice(a.type, T("Tipo"), T("Sigue: las siluetas van detrás del personaje. Estática: cada una se queda donde se dejó y se desvanece."),
                        {T("Sigue"), T("Estática")}));
  rows.push_back(choice(a.glow, T("Brillo"), T("Sí: las siluetas brillan como la bola del salto. No: color plano y transparente."),
                        {T("No"), T("Sí")}));
  rows.push_back(opens_after_images(T("Configurar After-image"), T("El color, cuántas siluetas hay, cuánto se separan y cuánto duran."),
                                    kLookPage));
  for (int i = 0; i < a.move_count; ++i)
    add_move(rows, a.move(i));
  for (int t = 0; a.move_of != nullptr && t < kTeamCount; ++t) {
    rows.push_back(opens_after_images(kTeams[t].name, T("Qué movimientos de cada personaje dejan siluetas."), kFirstTeam + t));
    rows.back().team = t;
  }
  return rows;
}

std::vector<Opt> look_rows(const AuroraAfterImages& a) {
  std::vector<Opt> rows = {
      choice(a.own_colour, T("Color"), T("Del personaje: cada uno, el de su bola de salto. Propio: el que elijas, para todos."),
             {T("Del personaje"), T("Propio")}),
      opens_after_images(T("Elegir color"), T("Abre el selector de color. Al elegir uno, Color pasa a Propio. Vale con brillo y sin brillo."), kColourPage),
      slider(&a.newest[*a.glow != 0], T("Intensidad"), T("Cuánto se ve la silueta más cercana al personaje."), 0, 100, 5, " %"),
      slider(a.frames_apart, T("Separación"),
             T("Cada cuántos fotogramas sale una silueta. Menos: más juntas. Más: más separadas. 60 fotogramas son un segundo."), 1, 30, 1,
             ""),
      slider(a.whole_at, T("Hueco junto al personaje"),
             T("Las siluetas se vuelven transparentes al acercarse al personaje, para no taparlo. Más: desde más lejos. 0: nunca."), 0, 20, 1, ""),
      slider(a.copies, T("Sigue: cuántas"), T("Solo para el tipo Sigue: cuántas siluetas van detrás del personaje."), 1, 15, 1, ""),
      slider(&a.oldest[*a.glow != 0], T("Sigue: intensidad final"), T("Solo para el tipo Sigue: cuánto se ve la última de la fila."), 0,
             100, 5, " %"),
      slider(a.fade_ms, T("Estática: duración"),
             T("Solo para el tipo Estática: lo que tarda cada silueta en desvanecerse. Más tiempo: se ven más a la vez."), 50, 3000, 50, " ms"),
  };
  if (*a.own_colour != 0)
    rows[0].tint = IM_COL32(a.rgb[0], a.rgb[1], a.rgb[2], 255);
  return rows;
}

// The colour picker (pc_menu_after_image_draw.inc): each tab, one of its parts, in the order of ColourPicker::Part.
std::vector<Category> colour_tabs() {
  const auto tab = [](const char* name, const char* id, const char* about) {
    return Category{T(name), id, {{T(name), T(about), Kind::Colour, [] { return 0; }, [](int) {}}}};
  };
  return {tab("Color", "col_shade", "Izquierda y derecha: más pálido o más vivo. Arriba y abajo: más claro o más oscuro. Las otras pestañas cambian el tono y la intensidad. Con el ratón, arrastra."),
          tab("Tono", "col_hue", "Izquierda y derecha: recorre el arcoíris. Las otras pestañas cambian la viveza y la intensidad. Con el ratón, arrastra."),
          tab("Intensidad", "col_strength", "Izquierda y derecha: cuánto se ven las siluetas. Las otras pestañas cambian el color y el tono. Con el ratón, arrastra.")};
}

std::vector<Category> team_tabs(const AuroraAfterImages& a, int team) {
  std::vector<Category> tabs;
  for (int member = 0; member < 3; ++member) {
    const int who = kTeams[team].characters[member];
    Category tab{kCharacters[who].name, kCharacters[who].word, {}, face_name(team, member)};
    for (int i = 0; i < a.count_of(who); ++i)
      add_move(tab.opts, a.move_of(who, i));
    tabs.push_back(std::move(tab));
  }
  return tabs;
}
