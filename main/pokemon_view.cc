#include "pokemon_view.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "PokemonSpecies.h"
#include "PokemonBattleTypes.h"
#include "pokemon_art.h"

using namespace ui;

namespace {

constexpr int kHeroScale2 = 4; // the card pictures: largest whole scale up to this that fits
constexpr int kHeroScale3 = 4; // the single-picture screens

std::string DexNumber(uint16_t id) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%03u", static_cast<unsigned>(id));
    return buf;
}

std::string TypesOf(const pokemon::SpeciesData* s) {
    std::string out = PokemonView::TypeName(s->primaryType);
    if (s->secondaryType != pokemon::PokemonType::None) {
        out += " · ";
        out += PokemonView::TypeName(s->secondaryType);
    }
    return out;
}

// "Tiến hóa ở cấp 16" from the species' own rules; "" when it does not evolve.
std::string EvolutionNote(uint16_t species) {
    for (const pokemon::EvolutionRule& r : pokemon::evolutionsFor(species)) {
        if (r.trigger == pokemon::EvolutionTrigger::Level) return "Tiến hóa ở cấp " + std::to_string(r.minimumLevel);
        if (r.trigger == pokemon::EvolutionTrigger::Item) return "Tiến hóa bằng vật phẩm";
    }
    return {};
}

// The picture of a species in the box x, y, w, h: the game's hero, or (file missing) a numbered disc.
void Picture(uint16_t species, int x, int y, int w, int h, int max_scale) {
    if (pokemon_art::DrawHero(species, x, y, w, h, max_scale)) return;
    const int r = std::min(w, h) / 2 - 4;
    Disc(x + w / 2, y + h / 2, r, kTrack);
    Ring(x + w / 2, y + h / 2, r, 3, kInk2);
    TextCenter(UiSize::kHuge, DexNumber(species), x + w / 2, y + h / 2 + Ascender(UiSize::kHuge) / 2 - 2, kBlack, kTrack,
               2 * r - 12);
}

std::string Hours(uint32_t minutes) {
    if (minutes < 60) return std::to_string(minutes) + " phút";
    return std::to_string(minutes / 60) + " giờ " + std::to_string(minutes % 60) + " phút";
}

// ♂ and ♀ as drawn marks (the fonts have no such glyphs), `size` px square at x, y.
void GenderMark(pokemon::Gender g, int x, int y, int size, uint8_t ink, uint8_t paper) {
    if (g != pokemon::Gender::Male && g != pokemon::Gender::Female) return;
    Shape s(static_cast<float>(x), static_cast<float>(y), static_cast<float>(size), 24, 3);
    if (g == pokemon::Gender::Male) {
        s.Circle(10, 14, 6).Line(14.5f, 9.5f, 20, 4).Poly({14.5f, 4, 20, 4, 20, 9.5f});
    } else {
        s.Circle(12, 8.5f, 6).Line(12, 14.5f, 12, 22).Line(8, 18.5f, 16, 18.5f);
    }
    s.Draw(ink, paper);
}

// Where each side's picture sits in a battle.
const Rect kOpponentArt{kW - kPad - 300, kStatusH + 6, 300, 224};
const Rect kPlayerArt{kPad, kStatusH + 6 + 236, 300, 224};

// A fighter's picture in its box: the front for the opponent, the back for the player (else the front),
// else a numbered disc.
void FighterArt(bool opponent, uint16_t species) {
    const Rect r = opponent ? kOpponentArt : kPlayerArt;
    if (!opponent && pokemon_art::DrawFile(pokemon_art::BackPath(species), r.x, r.y, r.w, r.h, 3)) return;
    if (pokemon_art::DrawHero(species, r.x, r.y, r.w, r.h, 3)) return;
    Disc(r.CenterX(), r.CenterY(), 90, kTrack);
    TextCenter(UiSize::kHuge, DexNumber(species), r.CenterX(), r.CenterY() + 14, kBlack, kTrack, 150);
}

int Permille(int have, int total) {
    if (total <= 0) return 0;
    return std::clamp(have * 1000 / total, 0, 1000);
}

std::vector<std::string> Lines(UiSize size, const std::string& text, int w, int n) { return Wrap(size, text, w, n); }

// A text with '\n' breaks wrapped to `w`, at most `n` lines in all; returns the baseline under the last.
int Paragraphs(UiSize size, const std::string& text, int x, int baseline, int w, int n, uint8_t ink, bool center) {
    size_t pos = 0;
    int used = 0;
    while (pos <= text.size() && used < n) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string para = text.substr(pos, end - pos);
        pos = end + 1;
        for (const std::string& line : Wrap(size, para, w, n - used)) {
            if (center) TextCenter(size, line, x + w / 2, baseline, ink, kWhite, w);
            else Text(size, line, x, baseline, ink, kWhite, w);
            baseline += LineHeight(size) + 2;
            if (++used >= n) break;
        }
        if (end == text.size()) break;
    }
    return baseline;
}

// The last `n` lines of a text with '\n' breaks wrapped to `w`: what happened last (a faint, "choose another") stays in view.
void LastLines(UiSize size, const std::string& text, int x, int baseline, int w, int n, uint8_t ink) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        for (std::string& line : Wrap(size, text.substr(pos, end - pos), w, 64)) lines.push_back(std::move(line));
        pos = end + 1;
    }
    for (size_t i = lines.size() > static_cast<size_t>(n) ? lines.size() - n : 0; i < lines.size(); ++i) {
        Text(size, lines[i], x, baseline, ink, kWhite, w);
        baseline += LineHeight(size) + 2;
    }
}

} // namespace

const char* PokemonView::TypeName(pokemon::PokemonType t) {
    using T = pokemon::PokemonType;
    switch (t) {
    case T::Normal: return "Thường";
    case T::Fire: return "Lửa";
    case T::Water: return "Nước";
    case T::Electric: return "Điện";
    case T::Grass: return "Cỏ";
    case T::Ice: return "Băng";
    case T::Fighting: return "Giác đấu";
    case T::Poison: return "Độc";
    case T::Ground: return "Đất";
    case T::Flying: return "Bay";
    case T::Psychic: return "Siêu linh";
    case T::Bug: return "Bọ";
    case T::Rock: return "Đá";
    case T::Ghost: return "Ma";
    case T::Dragon: return "Rồng";
    case T::Dark: return "Bóng tối";
    case T::Steel: return "Thép";
    case T::Fairy: return "Tiên";
    case T::None: break;
    }
    return "";
}

const char* PokemonView::GenderName(pokemon::Gender g) {
    switch (g) {
    case pokemon::Gender::Male: return "Đực";
    case pokemon::Gender::Female: return "Cái";
    default: return "";
    }
}

// ---- Step 1: the four cards -----------------------------------------------------

void PokemonView::ShowChoose(int selected, bool full, bool import_offer) {
    has_cards_ = true;
    has_back_ = true;
    option_count_ = 0;
    rows_.clear();
    confirm_ = {};
    companion_ = {};
    metalio_panel_clear();
    StatusBar();
    int y = Header("Chọn bạn đồng hành", true) + 8;
    int ty = y + Ascender(UiSize::kSmall);
    for (const std::string& line : Lines(UiSize::kSmall, "Bạn đồng hành lớn lên khi bạn đọc sách: lật trang đều đặn, đọc đủ phút.",
                                          kW - 2 * kPad, 2)) {
        Text(UiSize::kSmall, line, kPad, ty, kInk2);
        ty += LineHeight(UiSize::kSmall);
    }
    y = ty + 6;

    constexpr int kGap = 16, kCardH = 330;
    const int card_w = (kW - 2 * kPad - kGap) / 2;
    for (int i = 0; i < kStarterCount; ++i) {
        const uint16_t id = kStarters[i];
        const pokemon::SpeciesData* s = pokemon::speciesData(id);
        const Rect card{kPad + (i % 2) * (card_w + kGap), y + (i / 2) * (kCardH + kGap), card_w, kCardH};
        cards_[i] = card;
        const bool on = i == selected;
        RoundFrame(card, 22, on ? 5 : 2, on ? kBlack : kRule);
        Picture(id, card.x + 12, card.y + 22, card.w - 24, 190, kHeroScale2);
        TextCenter(UiSize::kLargeBold, s ? s->name : "?", card.CenterX(), card.y + 252, kBlack, kWhite, card.w - 24);
        if (s) TextCenter(UiSize::kSmall, "Hệ " + TypesOf(s), card.CenterX(), card.y + 288, kInk2, kWhite, card.w - 24);
        if (on) DrawIcon(Icon::kCheck, card.Right() - 14 - 34, card.y + 14, 34);
    }

    const int grid_bottom = y + 2 * kCardH + kGap;
    if (selected >= 0) {
        const std::string evo = EvolutionNote(kStarters[selected]);
        if (!evo.empty()) TextCenter(UiSize::kBody, evo, kW / 2, grid_bottom + 44, kInk2);
    }

    if (import_offer) { // a save from another reader waits at the card's root
        const Rect r{kPad, kH - 214, kW - 2 * kPad, 74};
        options_[0] = r;
        option_count_ = 1;
        RoundFrame(r, 37, 2, kInk2);
        TextMiddle(UiSize::kBodyBold, "Nhận save từ máy khác", r, true, kInk2);
    }
    confirm_ = {kPad, kH - 120, kW - 2 * kPad, 88};
    if (selected >= 0) {
        const pokemon::SpeciesData* s = pokemon::speciesData(kStarters[selected]);
        RoundFill(confirm_, 44, kBlack);
        TextMiddle(UiSize::kLargeBold, std::string("Chọn ") + (s ? s->name : ""), confirm_, true, kWhite, kBlack);
    } else {
        RoundFill(confirm_, 44, kTrack);
        TextMiddle(UiSize::kBody, "Chạm một Pokémon để chọn", confirm_, true, kInk3, kTrack);
    }
    metalio_panel_refresh(full ? METALIO_REFRESH_FULL : METALIO_REFRESH_GRAY);
}

// ---- Step 2: gender ---------------------------------------------------------------

void PokemonView::ShowGender(uint16_t species) {
    has_cards_ = false;
    has_back_ = true;
    rows_.clear();
    confirm_ = {};
    companion_ = {};
    metalio_panel_clear();
    StatusBar();
    int y = Header("Giới tính", true) + 20;
    const pokemon::SpeciesData* s = pokemon::speciesData(species);
    Picture(species, kPad, y, kW - 2 * kPad, 330, kHeroScale3);
    y += 330 + 24;
    TextCenter(UiSize::kHuge, s ? s->name : "?", kW / 2, y + 30, kBlack);
    TextCenter(UiSize::kBody, "Chọn giới tính cho bạn đồng hành", kW / 2, y + 84, kInk2);
    y += 126;

    constexpr int kGap = 16;
    const int w = (kW - 2 * kPad - kGap) / 2;
    const pokemon::Gender genders[2] = {pokemon::Gender::Male, pokemon::Gender::Female};
    option_count_ = 2;
    for (int i = 0; i < 2; ++i) {
        const Rect r{kPad + i * (w + kGap), y, w, 150};
        options_[i] = r;
        RoundFrame(r, 24, 3, kBlack);
        GenderMark(genders[i], r.CenterX() - 28, r.y + 22, 56, kBlack, kWhite);
        TextCenter(UiSize::kTitle, GenderName(genders[i]), r.CenterX(), r.y + 124, kBlack);
    }
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

// ---- Step 3: nickname -------------------------------------------------------------

void PokemonView::ShowNickAsk(uint16_t species, pokemon::Gender gender) {
    const pokemon::SpeciesData* s = pokemon::speciesData(species);
    ShowPrompt("Biệt danh", species, std::string(s ? s->name : "") + " · " + GenderName(gender),
               "Bạn muốn đặt biệt danh không?", {"Đặt biệt danh", "Dùng tên loài"});
}

// ---- The main screen ------------------------------------------------------------------

void PokemonView::ShowHub(const Hub& h) {
    has_cards_ = false;
    has_back_ = true;
    option_count_ = 0;
    rows_.clear();
    confirm_ = {};
    metalio_panel_clear();
    StatusBar();
    int y = Header("Pokémon", true) + 12;

    if (!h.banner.empty()) {
        const Rect b{kPad, y, kW - 2 * kPad, 84};
        RoundFill(b, 42, kBlack);
        DrawIcon(Icon::kInfo, b.x + 24, b.CenterY() - 20, 40, kWhite, kBlack);
        Text(UiSize::kLargeBold, h.banner, b.x + 84, b.CenterY() + Ascender(UiSize::kLargeBold) / 2 - 2, kWhite, kBlack,
             b.w - 84 - 70);
        DrawIcon(Icon::kNext, b.Right() - 56, b.CenterY() - 15, 30, kWhite, kBlack);
        confirm_ = b;
        y += b.h + 14;
    }

    const pokemon::SpeciesData* s = pokemon::speciesData(h.leader.speciesId);
    const uint8_t level = pokemon::levelForXp(h.leader.totalXp);
    const Rect c{kPad, y, kW - 2 * kPad, 230};
    companion_ = c;
    RoundFrame(c, 24, 2, kRule);
    Picture(h.leader.speciesId, c.x + 12, c.y + 18, 230, 194, kHeroScale2);
    const int tx = c.x + 262, tw = c.Right() - 20 - tx;
    const std::string species = s ? s->name : "";
    const std::string nick = h.leader.nickname[0]
                                 ? std::string(h.leader.nickname.data(), strnlen(h.leader.nickname.data(), h.leader.nickname.size()))
                                 : species;
    Text(UiSize::kTitle, nick, tx, c.y + 58, kBlack, kWhite, tw);
    const std::string lv = "Cấp " + std::to_string(level);
    Text(UiSize::kBody, lv, tx, c.y + 98, kInk2);
    GenderMark(h.leader.gender, tx + Width(UiSize::kBody, lv) + 10, c.y + 72, 34, kInk2, kWhite);
    ProgressBar({tx, c.y + 124, tw, 14}, Permille(h.hp, h.max_hp));
    Text(UiSize::kSmall, "HP " + std::to_string(h.hp) + " / " + std::to_string(h.max_hp), tx, c.y + 168, kInk2);
    if (level < 100) {
        const uint32_t from = pokemon::xpRequired(level), to = pokemon::xpRequired(level + 1);
        ProgressBar({tx, c.y + 186, tw, 10}, Permille(static_cast<int>(h.leader.totalXp - std::min(h.leader.totalXp, from)),
                                                      static_cast<int>(to - from)));
    }
    y += c.h + 14;

    static const Icon icons[] = {Icon::kApps, Icon::kSearch, Icon::kFolder, Icon::kBookmark, Icon::kCheck, Icon::kInfo};
    const int kRowH = h.menu.size() > 5 ? 92 : 104;
    for (size_t i = 0; i < h.menu.size(); ++i) {
        const Rect box{kPad, y, kW - 2 * kPad, kRowH};
        DrawIcon(icons[i % 6], box.x + 4, box.CenterY() - 20, 40);
        Text(UiSize::kLargeBold, h.menu[i], box.x + 72, box.CenterY() + Ascender(UiSize::kLargeBold) / 2 - 2, kBlack, kWhite,
             box.w - 72 - 50);
        DrawIcon(Icon::kNext, box.Right() - 30, box.CenterY() - 15, 30, kInk2);
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        rows_.push_back(box);
        y += kRowH;
    }
    Text(UiSize::kSmall, "Đã đọc " + Hours(h.lifetime_minutes) + " · huy hiệu " + std::to_string(h.badges) + "/8", kPad + 4,
         kH - 34, kInk3);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

// ---- A list -----------------------------------------------------------------------------

void PokemonView::ShowList(const std::string& title, const std::vector<ListRow>& rows, int page, int pages,
                           const std::string& hint) {
    has_cards_ = false;
    has_back_ = true;
    option_count_ = 0;
    rows_.clear();
    confirm_ = {};
    companion_ = {};
    metalio_panel_clear();
    StatusBar();
    int y = Header(title, true, pages > 1 ? std::to_string(page + 1) + "/" + std::to_string(pages) : std::string()) + 4;
    constexpr int kRowH = 112;
    for (const ListRow& r : rows) {
        const Rect box{kPad, y, kW - 2 * kPad, kRowH};
        const uint8_t ink = r.dim ? kInk3 : kBlack;
        int x = box.x + 8;
        if (r.species) {
            pokemon_art::DrawFile(pokemon_art::SpritePath(r.species), box.x + 4, box.y + 14, 92, 84, 3);
            x = box.x + 112;
        }
        const int right_w = r.value.empty() ? 0 : Width(UiSize::kBodyBold, r.value) + 16;
        const int w = box.Right() - 48 - x - right_w;
        Text(UiSize::kLargeBold, r.title, x, box.y + 50, ink, kWhite, w);
        if (!r.note.empty()) Text(UiSize::kSmall, r.note, x, box.y + 84, r.dim ? kInk3 : kInk2, kWhite, w);
        if (r.bar >= 0) ProgressBar({x, box.y + 92, std::min(w, 240), 10}, r.bar);
        if (!r.value.empty()) TextRight(UiSize::kBodyBold, r.value, box.Right() - 48, box.y + 62, ink);
        if (r.mark) DrawIcon(Icon::kCheck, box.Right() - 36, box.CenterY() - 14, 28, kInk2);
        else DrawIcon(Icon::kNext, box.Right() - 30, box.CenterY() - 14, 26, kInk3);
        HLine(box.x, box.Bottom() - 1, box.w, 1, kRule);
        rows_.push_back(box);
        y += kRowH;
    }
    if (rows.empty()) TextCenter(UiSize::kBody, "Chưa có gì ở đây.", kW / 2, 300, kInk2);
    if (pages > 1) PageFooter(page, pages, false);
    else if (!hint.empty()) TextCenter(UiSize::kSmall, hint, kW / 2, kH - 36, kInk3);
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

// ---- A summary ------------------------------------------------------------------------

void PokemonView::ShowSummary(const Summary& sm) {
    has_cards_ = false;
    has_back_ = true;
    rows_.clear();
    confirm_ = {};
    companion_ = {};
    metalio_panel_clear();
    StatusBar();
    int y = Header("Tóm tắt", true) + 10;
    const pokemon::SpeciesData* s = pokemon::speciesData(sm.record.speciesId);
    const uint8_t level = pokemon::levelForXp(sm.record.totalXp);

    Picture(sm.record.speciesId, kPad, y, 250, 190, 3);
    const int tx = kPad + 270, tw = kW - kPad - tx;
    const std::string species = s ? s->name : "";
    const std::string nick = sm.record.nickname[0]
                                 ? std::string(sm.record.nickname.data(), strnlen(sm.record.nickname.data(), sm.record.nickname.size()))
                                 : species;
    Text(UiSize::kTitle, nick, tx, y + 44, kBlack, kWhite, tw);
    std::string sub = s ? "Hệ " + TypesOf(s) : "";
    if (!species.empty() && species != nick) sub = species + " · " + sub;
    Text(UiSize::kSmall, sub, tx, y + 80, kInk2, kWhite, tw);
    const std::string lv = "Cấp " + std::to_string(level);
    Text(UiSize::kBodyBold, lv, tx, y + 118);
    GenderMark(sm.record.gender, tx + Width(UiSize::kBodyBold, lv) + 10, y + 94, 30, kInk2, kWhite);
    if (pokemon::isRecordShiny(sm.record)) Text(UiSize::kSmallBold, "Dị sắc", tx + Width(UiSize::kBodyBold, lv) + 52, y + 118, kInk2);
    ProgressBar({tx, y + 136, tw, 14}, Permille(sm.hp, sm.max_hp));
    Text(UiSize::kSmall, "HP " + std::to_string(sm.hp) + " / " + std::to_string(sm.max_hp) + (sm.status.empty() ? "" : " · " + sm.status),
         tx, y + 176, kInk2, kWhite, tw);
    y += 206;
    if (level < 100) {
        const uint32_t from = pokemon::xpRequired(level), to = pokemon::xpRequired(level + 1);
        ProgressBar({kPad, y, kW - 2 * kPad, 10},
                    Permille(static_cast<int>(sm.record.totalXp - std::min(sm.record.totalXp, from)), static_cast<int>(to - from)));
        TextRight(UiSize::kCaption, "XP đến cấp " + std::to_string(level + 1), kW - kPad, y + 34, kInk3);
    }
    y += 52;

    static const char* const kStatNames[5] = {"HP", "Tấn công", "Phòng thủ", "Đặc biệt", "Tốc độ"};
    const int cell = (kW - 2 * kPad) / 5;
    for (int i = 0; i < 5; ++i) {
        const int cx = kPad + i * cell + cell / 2;
        TextCenter(UiSize::kCaption, kStatNames[i], cx, y + 16, kInk3, kWhite, cell - 4);
        TextCenter(UiSize::kLargeBold, std::to_string(sm.stats[i]), cx, y + 56, kBlack);
        TextCenter(UiSize::kCaption, "IV " + std::to_string(sm.iv[i]), cx, y + 84, kInk3, kWhite, cell - 4);
    }
    y += 100;
    HLine(kPad, y, kW - 2 * kPad);
    y += 8;
    for (const Summary::Move& m : sm.moves) {
        Text(UiSize::kBodyBold, m.name, kPad + 8, y + 40, kBlack, kWhite, 300);
        Text(UiSize::kSmall, m.type, kPad + 320, y + 40, kInk2, kWhite, 150);
        TextRight(UiSize::kSmall, "PP " + std::to_string(m.pp) + "/" + std::to_string(m.max_pp), kW - kPad - 8, y + 40, kInk2);
        HLine(kPad, y + 60, kW - 2 * kPad);
        y += 62;
    }
    if (sm.moves.empty()) {
        Text(UiSize::kSmall, "Chưa biết chiêu nào.", kPad + 8, y + 36, kInk3);
        y += 62;
    }

    // Buttons, two to a row, at the bottom.
    option_count_ = static_cast<int>(std::min<size_t>(sm.buttons.size(), 8));
    const int rows_n = (option_count_ + 1) / 2;
    constexpr int kBtnH = 78, kGap = 12;
    const int w = (kW - 2 * kPad - kGap) / 2;
    int by = kH - 20 - rows_n * (kBtnH + kGap) + kGap;

    // The notes, as many as fit over the buttons.
    int ny = y + 8 + Ascender(UiSize::kSmall);
    for (const std::string& note : sm.notes) {
        if (ny + 8 > by) break;
        Text(UiSize::kSmall, note, kPad + 8, ny, kInk2, kWhite, kW - 2 * kPad - 16);
        ny += LineHeight(UiSize::kSmall) + 2;
    }
    for (int i = 0; i < option_count_; ++i) {
        const bool last_odd = i == option_count_ - 1 && option_count_ % 2 == 1;
        const Rect r{kPad + (last_odd ? 0 : (i % 2) * (w + kGap)), by + (i / 2) * (kBtnH + kGap), last_odd ? kW - 2 * kPad : w, kBtnH};
        options_[i] = r;
        RoundFrame(r, 39, 3, kBlack);
        TextMiddle(UiSize::kBodyBold, sm.buttons[i], r, true);
    }
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

// ---- A message with buttons ----------------------------------------------------------

void PokemonView::ShowPrompt(const std::string& title, uint16_t species, const std::string& heading, const std::string& text,
                             const std::vector<std::string>& buttons, bool back, const std::string& art_file) {
    has_cards_ = false;
    has_back_ = back;
    rows_.clear();
    confirm_ = {};
    companion_ = {};
    metalio_panel_clear();
    StatusBar();
    int y = Header(title, back) + 16;
    if (!art_file.empty() && pokemon_art::DrawFile(art_file, kPad, y, kW - 2 * kPad, 330, 8)) {
        y += 330 + 20;
    } else if (species) {
        Picture(species, kPad, y, kW - 2 * kPad, 330, kHeroScale3);
        y += 330 + 20;
    } else {
        y += 60;
    }
    TextCenter(UiSize::kHuge, heading, kW / 2, y + 30, kBlack, kWhite, kW - 2 * kPad);
    y += 70;
    if (!text.empty()) Paragraphs(UiSize::kBody, text, kPad, y + 24, kW - 2 * kPad, 6, kInk2, true);

    option_count_ = static_cast<int>(std::min<size_t>(buttons.size(), 8));
    constexpr int kBtnH = 96, kGap = 16;
    int by = kH - 24 - option_count_ * (kBtnH + kGap) + kGap;
    for (int i = 0; i < option_count_; ++i) {
        const Rect r{kPad, by + i * (kBtnH + kGap), kW - 2 * kPad, kBtnH};
        options_[i] = r;
        if (i == 0) {
            RoundFill(r, 48, kBlack);
            TextMiddle(UiSize::kLargeBold, buttons[i], r, true, kWhite, kBlack);
        } else {
            RoundFrame(r, 48, 3, kBlack);
            TextMiddle(UiSize::kLargeBold, buttons[i], r, true, kBlack, kWhite);
        }
    }
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

// ---- A battle ---------------------------------------------------------------------------

void PokemonView::ShowBattle(const Battle& b, bool full) {
    has_cards_ = false;
    has_back_ = false;
    rows_.clear();
    confirm_ = {};
    companion_ = {};
    metalio_panel_clear();
    StatusBar();

    auto info = [&](const Fighter& f, int x, int y, int w, bool numbers) {
        Text(UiSize::kLargeBold, f.name, x, y + 30, kBlack, kWhite, w);
        const std::string lv = "Lv " + std::to_string(f.level);
        Text(UiSize::kBody, lv, x, y + 66, kInk2);
        GenderMark(f.gender, x + Width(UiSize::kBody, lv) + 10, y + 42, 28, kInk2, kWhite);
        if (f.shiny) Text(UiSize::kSmall, "Dị sắc", x + Width(UiSize::kBody, lv) + 52, y + 66, kInk2);
        ProgressBar({x, y + 84, w, 16}, Permille(f.hp, f.max_hp), true);
        std::string line = numbers ? "HP " + std::to_string(f.hp) + " / " + std::to_string(f.max_hp) : std::string("HP");
        if (!f.status.empty()) line += " · " + f.status;
        Text(UiSize::kSmall, line, x, y + 126, kInk2, kWhite, w);
    };

    int y = kStatusH + 6;
    info(b.opponent, kPad, y + 6, 300, false);
    FighterArt(true, b.opponent.species);
    y += 236;
    FighterArt(false, b.player.species);
    info(b.player, kW - kPad - 300, y + 30, 300, true);
    y += 240;

    // The log.
    const Rect box{kPad, y, kW - 2 * kPad, 168};
    RoundFrame(box, 18, 2, kRule);
    LastLines(UiSize::kBody, b.log, box.x + 20, box.y + 40, box.w - 40, 5, kBlack);
    y += box.h + 16;

    if (!b.menu_title.empty()) {
        Text(UiSize::kSmallBold, b.menu_title, kPad + 4, y + 18, kInk2);
        y += 28;
    }
    option_count_ = static_cast<int>(std::min<size_t>(b.buttons.size(), 8));
    const int bottom = kH - (b.back_button ? 96 : 14);
    constexpr int kGap = 12;
    const int w = (kW - 2 * kPad - kGap) / 2;
    const int rows_n = (option_count_ + 1) / 2;
    const int bh = rows_n == 0 ? 0 : std::min(104, (bottom - y - (rows_n - 1) * kGap) / rows_n);
    for (int i = 0; i < option_count_; ++i) {
        const BattleButton& bt = b.buttons[i];
        const bool wide = i == option_count_ - 1 && option_count_ % 2 == 1;
        const Rect r{kPad + (wide ? 0 : (i % 2) * (w + kGap)), y + (i / 2) * (bh + kGap), wide ? kW - 2 * kPad : w, bh};
        options_[i] = r;
        RoundFrame(r, 22, 3, bt.enabled ? kBlack : kRule);
        if (bt.sub.empty()) {
            TextMiddle(UiSize::kLargeBold, bt.label, r, true, bt.enabled ? kBlack : kInk3);
        } else {
            TextCenter(UiSize::kBodyBold, bt.label, r.CenterX(), r.y + r.h / 2 - 2, bt.enabled ? kBlack : kInk3, kWhite, r.w - 20);
            TextCenter(UiSize::kSmall, bt.sub, r.CenterX(), r.y + r.h / 2 + 30, bt.enabled ? kInk2 : kInk3, kWhite, r.w - 20);
        }
    }
    if (b.back_button) {
        const Rect r{kPad, kH - 84, kW - 2 * kPad, 68};
        confirm_ = r;
        RoundFrame(r, 34, 2, kInk2);
        TextMiddle(UiSize::kBodyBold, "‹  Quay lại", r, true, kInk2);
    }
    metalio_panel_refresh(full ? METALIO_REFRESH_FULL : METALIO_REFRESH_GRAY);
}

// ---- The trainer card ----------------------------------------------------------------------

void PokemonView::ShowCard(const Card& c) {
    has_cards_ = false;
    has_back_ = true;
    rows_.clear();
    confirm_ = {};
    companion_ = {};
    metalio_panel_clear();
    StatusBar();
    int y = Header("Thẻ huấn luyện viên", true) + 14;

    // The companion.
    const Rect strip{kPad, y, kW - 2 * kPad, 140};
    RoundFrame(strip, 22, 2, kRule);
    Picture(c.leader.speciesId, strip.x + 8, strip.y + 10, 170, 120, 2);
    const pokemon::SpeciesData* s = pokemon::speciesData(c.leader.speciesId);
    const std::string species = s ? s->name : "";
    const std::string nick = c.leader.nickname[0]
                                 ? std::string(c.leader.nickname.data(), strnlen(c.leader.nickname.data(), c.leader.nickname.size()))
                                 : species;
    const int tx = strip.x + 196;
    Text(UiSize::kTitle, nick, tx, strip.y + 62, kBlack, kWhite, strip.Right() - 16 - tx);
    Text(UiSize::kBody, "Cấp " + std::to_string(pokemon::levelForXp(c.leader.totalXp)) + "  ·  bạn đồng hành", tx, strip.y + 104, kInk2,
         kWhite, strip.Right() - 16 - tx);
    y += strip.h + 14;

    // Badges: 4 x 2.
    y = Section("Huy hiệu", y) + 6;
    const int cell_w = (kW - 2 * kPad) / 4;
    for (int i = 0; i < 8; ++i) {
        const Rect cell{kPad + (i % 4) * cell_w, y + (i / 4) * 116, cell_w, 112};
        const bool won = (c.progress >> i) & 1;
        const pokemon::GymData* g = pokemon::gymData(static_cast<uint8_t>(i + 1));
        if (won && pokemon_art::DrawFile(pokemon_art::BadgePath(i + 1), cell.x + 14, cell.y + 4, cell_w - 28, 74, 4)) {
            // drawn
        } else {
            Disc(cell.CenterX(), cell.y + 40, 30, won ? kInk2 : kTrack);
            if (won) DrawIcon(Icon::kCheck, cell.CenterX() - 14, cell.y + 26, 28, kWhite, kInk2);
        }
        if (g) TextCenter(UiSize::kCaption, g->leaderName, cell.CenterX(), cell.y + 104, won ? kBlack : kInk3, kWhite, cell_w - 6);
    }
    y += 2 * 116 + 8;

    const int elite = __builtin_popcount((c.progress >> 8) & 0xF);
    const bool champion = (c.progress >> 12) & 1;
    struct Line {
        std::string label, value;
    };
    const Line lines[] = {
        {"Tứ Đại Thiên Vương", std::to_string(elite) + " / 4"},
        {"Nhà vô địch", champion ? "Đã đánh bại" : "Chưa"},
        {"Thời gian đọc", Hours(c.lifetime_minutes)},
        {"Pokédex", "đã gặp " + std::to_string(c.seen) + " · đã bắt " + std::to_string(c.caught) + " / 151"},
        {"Pokémon sở hữu", std::to_string(c.owned)},
    };
    for (const Line& l : lines) {
        Text(UiSize::kBody, l.label, kPad + 8, y + 36, kInk2);
        TextRight(UiSize::kBodyBold, l.value, kW - kPad - 8, y + 36);
        HLine(kPad, y + 52, kW - 2 * kPad);
        y += 58;
    }

    option_count_ = static_cast<int>(std::min<size_t>(c.buttons.size(), 8));
    constexpr int kBtnH = 78, kGap = 12;
    const int w = (kW - 2 * kPad - kGap) / 2;
    const int rows_n = (option_count_ + 1) / 2;
    const int by = kH - 20 - rows_n * (kBtnH + kGap) + kGap;
    for (int i = 0; i < option_count_; ++i) {
        const bool last_odd = i == option_count_ - 1 && option_count_ % 2 == 1;
        const Rect r{kPad + (last_odd ? 0 : (i % 2) * (w + kGap)), by + (i / 2) * (kBtnH + kGap), last_odd ? kW - 2 * kPad : w, kBtnH};
        options_[i] = r;
        RoundFrame(r, 39, 3, kBlack);
        TextMiddle(UiSize::kBodyBold, c.buttons[i], r, true);
    }
    metalio_panel_refresh(METALIO_REFRESH_FULL);
}

void PokemonView::BattleArtFrame(bool opponent_side, uint16_t species, const std::string& overlay, bool hidden) {
    const Rect r = opponent_side ? kOpponentArt : kPlayerArt;
    Fill(r, kWhite);
    if (!hidden) FighterArt(opponent_side, species);
    if (!overlay.empty()) pokemon_art::DrawFile(overlay, r.x, r.y, r.w, r.h, 2, true);
    metalio_panel_refresh_area(METALIO_REFRESH_FAST, r.x, r.y, r.w, r.h);
}

void PokemonView::ShowError(const std::string& text) {
    const Rect box{kPad, kH / 2 - 90, kW - 2 * kPad, 180};
    RoundFill(box, 20, kWhite);
    RoundFrame(box, 20, 3, kBlack);
    int y = box.y + 56;
    for (const std::string& line : Lines(UiSize::kBody, text, box.w - 48, 3)) {
        TextCenter(UiSize::kBody, line, box.CenterX(), y, kBlack, kWhite);
        y += LineHeight(UiSize::kBody) + 4;
    }
    metalio_panel_refresh(METALIO_REFRESH_GRAY);
}

PokemonView::Hit PokemonView::HitTest(int x, int y) const {
    if (has_back_ && BackButton().Hit(x, y, 12)) return {Kind::kBack, -1};
    if (has_cards_) {
        for (int i = 0; i < kStarterCount; ++i) {
            if (cards_[i].Hit(x, y)) return {Kind::kCard, i};
        }
    }
    for (int i = 0; i < option_count_; ++i) {
        if (options_[i].Hit(x, y)) return {Kind::kOption, i};
    }
    if (confirm_.Hit(x, y)) return {Kind::kConfirm, -1};
    if (companion_.Hit(x, y) && !rows_.empty()) return {Kind::kCard, 0};
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].Hit(x, y)) return {Kind::kRow, static_cast<int>(i)};
    }
    return {};
}
