#include "pokemon_app.h"

#include <algorithm>
#include <cstring>

#include "PokemonDevice.h"
#include "PokemonGame.h"
#include "pokemon_art.h"
#include "pokemon_move_effect.h"
#include "metalio_bsp.h"

#include <sys/stat.h>
#include <cstdio>

using namespace pokemon;

namespace {

constexpr size_t kNicknameBytes = 32; // what a save keeps
// The limit is in bytes (UTF-8), not letters: a Vietnamese letter with a mark takes 2-3 of them.
constexpr const char* kNicknameTooLong = "Biệt danh dài quá (tối đa 32 chữ không dấu; mỗi chữ có dấu tính như 2–3 chữ).";
constexpr const char* kSaveFile = "/pokemon-save.bin"; // the save as one file, at the card's root where a PC sees it

PokemonService& Game() { return devicePokemonService(); }

std::string StatusName(Ailment a) {
    switch (a) {
    case Ailment::Paralysis: return "Tê liệt";
    case Ailment::Sleep: return "Ngủ say";
    case Ailment::Freeze: return "Đóng băng";
    case Ailment::Burn: return "Bỏng";
    case Ailment::Poison: return "Trúng độc";
    case Ailment::Confusion: return "Rối loạn";
    default: return {};
    }
}

std::string ItemLabel(uint8_t id) {
    const ItemData* d = itemData(id);
    return d ? d->name : "Vật phẩm";
}

int Permille(int have, int total) { return total <= 0 ? 0 : std::clamp(have * 1000 / total, 0, 1000); }

// Why a battle did not start (PokemonBattle::Start*).
std::string NoBattleText(const PokemonBattle& b) {
    return b.end() == PokemonBattle::End::Error ? "Không đọc được dữ liệu trận đấu. Kiểm tra thẻ nhớ."
                                                : "Không có Pokémon nào đủ sức chiến đấu. Hãy đọc thêm để hồi phục.";
}

// A screen holds `fit` buttons or rows at most (a battle 8, PokemonView::ShowBattle; a list kRowsPerPage). More
// items than that show `fit` - 1 to a page, the last button or row ("Trang sau") turning the page.
constexpr int kBattleButtons = 8;
struct ItemPage {
    int index = 0, first = 0, count = 0, pages = 1;
};
ItemPage PageOf(size_t items, int page, int fit) {
    const int n = static_cast<int>(items);
    if (n <= fit) return {0, 0, n, 1};
    const int per = fit - 1;
    const int pages = (n + per - 1) / per;
    const int index = std::clamp(page, 0, pages - 1);
    return {index, index * per, std::min(per, n - index * per), pages};
}
std::string PageNote(const ItemPage& pg) { return "Trang " + std::to_string(pg.index + 1) + "/" + std::to_string(pg.pages); }

} // namespace

// ---- Small helpers -------------------------------------------------------------------------

bool PokemonApp::Refresh() { return Game().loadSnapshot(snap_) == ServiceStatus::Ok; }

BattleRecordEntry PokemonApp::MovesOf(const PokemonRecord& r) const { return Game().peekBattleMoves(r); }

uint16_t PokemonApp::MaxHp(const PokemonRecord& r) const {
    const BaseStats* bs = baseStatsFor(r.speciesId);
    if (!bs) return 1;
    // ensureIvEv, as the game does: one that never fought has its IVs rolled now, not shown as 0.
    const IvEvEntry ive = Game().ensureIvEv(r.recordId, isRecordShiny(r));
    constexpr size_t hp = static_cast<size_t>(StatIndex::Hp);
    return battleMaxHp(bs->hp, levelForXp(r.totalXp), ive.iv[hp], ive.ev[hp]);
}

int PokemonApp::CurrentHp(const PokemonRecord& r) const { return std::min<int>(MovesOf(r).currentHp, MaxHp(r)); }

std::string PokemonApp::NameOf(const PokemonRecord& r) const {
    if (r.nickname[0]) return std::string(r.nickname.data(), strnlen(r.nickname.data(), r.nickname.size()));
    return PokemonBattle::SpeciesName(r.speciesId);
}

int PokemonApp::OwnedCount(uint8_t id) const {
    const PokemonState& s = snap_.state;
    if (id >= 1 && id <= EVOLUTION_ITEM_COUNT) return s.itemCounts[id - 1];
    if (id == PP_UP_ITEM_ID) return s.ppUpCount;
    if (id >= BATTLE_BOOST_ITEM_ID_FIRST && id <= BATTLE_BOOST_ITEM_ID_LAST) return s.battleBoostCounts[id - BATTLE_BOOST_ITEM_ID_FIRST];
    if (id >= VITAMIN_ITEM_ID_FIRST && id <= VITAMIN_ITEM_ID_LAST) return s.vitaminCounts[id - VITAMIN_ITEM_ID_FIRST];
    if (id > EVOLUTION_ITEM_COUNT && static_cast<size_t>(id - EVOLUTION_ITEM_COUNT - 1) < s.bagCounts.size()) {
        return s.bagCounts[id - EVOLUTION_ITEM_COUNT - 1];
    }
    return 0;
}

std::vector<uint8_t> PokemonApp::OwnedItems() const {
    std::vector<uint8_t> out;
    for (uint8_t id = 1; id <= ITEM_COUNT; ++id) {
        if (OwnedCount(id) > 0 && itemData(id)) out.push_back(id);
    }
    return out;
}

PokemonView::Summary PokemonApp::SummaryOf(const PokemonRecord& r, bool party) const {
    PokemonView::Summary s;
    s.record = r;
    s.hp = static_cast<uint16_t>(CurrentHp(r));
    s.max_hp = MaxHp(r);
    const BattleRecordEntry e = MovesOf(r);
    s.status = StatusName(e.status);
    const BaseStats* bs = baseStatsFor(r.speciesId);
    const IvEvEntry ive = Game().ensureIvEv(r.recordId, isRecordShiny(r));
    const uint8_t level = levelForXp(r.totalXp);
    s.stats[0] = s.max_hp;
    if (bs) {
        s.stats[1] = battleWorkingStat(bs->attack, level, ive.iv[1], ive.ev[1]);
        s.stats[2] = battleWorkingStat(bs->defense, level, ive.iv[2], ive.ev[2]);
        s.stats[3] = battleWorkingStat(bs->special, level, ive.iv[3], ive.ev[3]);
        s.stats[4] = battleWorkingStat(bs->speed, level, ive.iv[4], ive.ev[4]);
    }
    for (size_t i = 0; i < 5; ++i) s.iv[i] = ive.iv[i];
    for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
        const MoveData* m = moveData(e.moves[i]);
        if (!m) continue;
        s.moves.push_back({m->name, PokemonView::TypeName(m->type), e.pp[i], maxPpFor(m->pp, e.ppUp[i])});
    }
    // What the game's summary tells besides: XP, where it was met, how it evolves, the prompts.
    const LevelXpProgress xp = levelXpProgress(r.totalXp);
    s.notes.push_back(xp.required == 0 ? "Cấp tối đa" : "XP " + std::to_string(xp.earned) + " / " + std::to_string(xp.required));
    if (r.caughtLevel) s.notes.push_back("Gặp ở cấp " + std::to_string(r.caughtLevel));
    const auto evolutions = evolutionsFor(r.speciesId);
    if (evolutions.empty()) s.notes.push_back("Không tiến hóa thêm");
    for (const EvolutionRule& rule : evolutions) {
        s.notes.push_back("Tiến hóa thành " + PokemonBattle::SpeciesName(rule.targetSpeciesId) +
                          (rule.trigger == EvolutionTrigger::Level ? " ở cấp " + std::to_string(rule.minimumLevel)
                                                                   : " bằng " + ItemLabel(static_cast<uint8_t>(rule.item))));
    }
    const bool prompts = (r.flags & recordFlag(RecordFlag::EvolutionPromptsDisabled)) == 0;
    s.leader = party && !snap_.party.empty() && snap_.party[0].recordId == r.recordId;
    // The game's actions (collectionActions): the same set and order.
    const bool evolve = levelEvolutionAvailable(r) != nullptr;
    if (evolve) s.buttons.push_back("Tiến hóa");
    s.buttons.push_back("Chiêu");
    if (party) {
        if (snap_.partyCount > 1) {
            s.buttons.push_back("Đổi vị trí");
            s.buttons.push_back("Gửi vào hộp PC");
        }
    } else {
        if (snap_.partyCount < PARTY_SIZE) s.buttons.push_back("Đưa vào đội");
        s.buttons.push_back("Thả đi");
    }
    s.buttons.push_back("Đổi tên");
    s.buttons.push_back(prompts ? "Hỏi tiến hóa: Bật" : "Hỏi tiến hóa: Tắt");
    return s;
}

std::string PokemonApp::BannerText() const {
    const PendingEvent* front = pendingEventFront(snap_.state);
    if (!front) return {};
    switch (front->kind) {
    case PendingEventKind::Encounter: return "Pokémon hoang dã!";
    case PendingEventKind::Trainer: return "Có người thách đấu!";
    case PendingEventKind::Item: return "Có vật phẩm mới!";
    case PendingEventKind::Evolution: return "Pokémon có thể tiến hóa!";
    case PendingEventKind::MoveLearn: return "Có chiêu mới để học!";
    case PendingEventKind::None: break;
    }
    return {};
}

bool PokemonApp::HasNotice() {
    PokemonSnapshot snap;
    if (Game().loadSnapshot(snap) != ServiceStatus::Ok) return false;
    return pendingEventFront(snap.state) != nullptr;
}

std::string PokemonApp::ExploreNote(bool sd_ok) {
    if (!sd_ok) return "Cần thẻ nhớ";
    PokemonSnapshot snap;
    if (Game().loadSnapshot(snap) != ServiceStatus::Ok || snap.partyCount == 0) {
        return "Chọn bạn đồng hành, lớn lên khi bạn đọc sách";
    }
    const SpeciesData* s = speciesData(snap.party[0].speciesId);
    std::string note = std::string(s ? s->name : "Pokémon") + " · cấp " + std::to_string(levelForXp(snap.party[0].totalXp));
    if (pendingEventFront(snap.state)) note += " · ! có sự kiện";
    return note;
}

// ---- Entering and redrawing ---------------------------------------------------------------

void PokemonApp::Close() {
    battle_.reset(); // its encounter or trainer stays queued; HP/PP were saved after every action
    closed_ = true;
}

void PokemonApp::ClearReceived() {
    const ServiceStatus st = Game().clearReceivedItems();
    // A card that reads but will not take a write: the list stays saved, and showing it again on every way out
    // of the message (OK, Back, the main screen) would leave no way out of the game at all.
    if (st != ServiceStatus::Ok && st != ServiceStatus::NotApplicable) received_unclearable_ = true;
}

void PokemonApp::Open() {
    closed_ = false;
    received_unclearable_ = false;
    battle_.reset(); // a battle left mid-way (the quick panel, USB) is over: it is not on screen any more
    prefs_ = LoadPrefs();
    const ServiceStatus st = Game().loadSnapshot(snap_);
    if (st == ServiceStatus::Empty) {
        starter_sel_ = -1;
        ShowChoose();
    } else if (st == ServiceStatus::Ok && snap_.partyCount > 0) {
        ShowNext(); // as the game opens: the items received, else what waits, else the main screen
    } else {
        // An unreadable save (cut by a power loss, a bad import): not a dead end, a save file on the card can replace
        // it (the old one goes to the backup folder).
        screen_ = Screen::SaveError;
        error_offers_import_ = pokemon_art::FileExists(std::string(METALIO_SD_MOUNT) + kSaveFile);
        view_.ShowPrompt("Pokémon", 0, "Không đọc được save",
                         error_offers_import_
                             ? "Dữ liệu Pokémon trên thẻ nhớ hỏng hoặc không đọc được. Có thể cài tệp pokemon-save.bin ở gốc thẻ thay cho nó."
                             : "Dữ liệu Pokémon trên thẻ nhớ hỏng hoặc không đọc được. Chép một tệp pokemon-save.bin (Xuất save) vào gốc thẻ để cài lại.",
                         error_offers_import_ ? std::vector<std::string>{"Nhập save", "Thoát"} : std::vector<std::string>{"Thoát"});
    }
}

void PokemonApp::ShowChoose() {
    screen_ = Screen::Choose;
    view_.ShowChoose(starter_sel_, true, pokemon_art::FileExists(std::string(METALIO_SD_MOUNT) + kSaveFile));
}

void PokemonApp::AskImport(bool from_choose) {
    import_from_choose_ = from_choose;
    if (!pokemon_art::FileExists(std::string(METALIO_SD_MOUNT) + kSaveFile)) {
        Show("Chưa có tệp", "Hãy chép tệp pokemon-save.bin vào gốc thẻ nhớ trước.", from_choose ? Screen::Choose : Screen::Settings);
        return;
    }
    screen_ = Screen::ImportAsk;
    if (from_choose) {
        view_.ShowPrompt("Nhận save", 0, "Dùng save từ máy khác?",
                         "Tệp pokemon-save.bin ở gốc thẻ nhớ sẽ được cài: đội hình, hộp PC, vật phẩm và huy hiệu.",
                         {"Hủy", "Nhận save"});
    } else {
        view_.ShowPrompt("Nhập save", 0, "Thay save hiện tại?",
                         "Save đang có sẽ được cất vào thư mục .inkdesk/pokemon/pokemon-backup trên thẻ.", {"Hủy", "Nhập save"});
    }
}

void PokemonApp::ShowNext() {
    if (!Refresh() || snap_.partyCount == 0) {
        Open();
        return;
    }
    bool received = false;
    for (uint8_t n : snap_.state.receivedItems) received = received || n > 0;
    if ((!received || received_unclearable_) && pendingEventFront(snap_.state)) ShowEvent();
    else ShowHub(); // lists the items received first
}

void PokemonApp::ShowPartyMove() {
    if (!Refresh()) return;
    screen_ = Screen::PartyMove;
    std::vector<PokemonView::ListRow> rows;
    for (int i = 0; i < snap_.partyCount; ++i) {
        const PokemonRecord& r = snap_.party[i];
        const bool self = r.recordId == picked_.recordId;
        rows.push_back({"Vị trí " + std::to_string(i + 1) + (i == 0 ? " · đầu đội" : ""), self ? NameOf(r) + " (đang ở đây)" : NameOf(r),
                        "", r.speciesId, -1, self, false});
    }
    view_.ShowList("Đưa " + NameOf(picked_) + " đến", rows, 0, 1, "Chạm vị trí mới trong đội");
}

void PokemonApp::Redraw() {
    if (closed_) return;
    switch (screen_) {
    case Screen::Choose: ShowChoose(); break;
    case Screen::PartyMove: ShowPartyMove(); break;
    case Screen::Gender: view_.ShowGender(species_); break;
    case Screen::Nick: view_.ShowNickAsk(species_, gender_); break;
    case Screen::Party: ShowParty(); break;
    case Screen::Summary: ShowSummary(); break;
    case Screen::ReleaseAsk:
    case Screen::EvolveAsk: ShowSummary(); break;
    case Screen::Moveset: ShowMoveset(); break;
    case Screen::MovePick: ShowMovePick(); break;
    case Screen::Box: ShowBox(); break;
    case Screen::Dex: ShowDex(); break;
    case Screen::DexDetail: ShowDexDetail(dex_species_); break;
    case Screen::Bag: ShowBag(); break;
    case Screen::ItemTarget: ShowItemTarget(); break;
    case Screen::ItemSlot: ShowItemSlot(); break;
    case Screen::Gyms: ShowGyms(); break;
    case Screen::Event: ShowEvent(); break;
    case Screen::MoveLearn: ShowMoveLearn(); break;
    case Screen::Battle: ShowBattle(true); break;
    case Screen::BattleEnd: ShowBattleEnd(); break;
    case Screen::Card: ShowCard(); break;
    case Screen::Settings:
    case Screen::Reset1:
    case Screen::Reset2: ShowSettings(); break;
    case Screen::ImportAsk:
        if (import_from_choose_) Open(); // the first-companion screen, or the save error again
        else ShowSettings();
        break;
    case Screen::Hof: ShowHof(); break;
    case Screen::SaveError: Open(); break;
    case Screen::Hub:
    case Screen::GymAsk:
    case Screen::Message: ShowHub(); break;
    }
}

// ---- The main screen and the reading events -----------------------------------------------

void PokemonApp::ShowHub() {
    if (!Refresh() || snap_.partyCount == 0) {
        Open();
        return;
    }
    // Items that arrived while reading are listed once.
    bool any = false;
    for (uint8_t n : snap_.state.receivedItems) any = any || n > 0;
    if (any && !received_unclearable_) {
        ShowNotice();
        return;
    }
    screen_ = Screen::Hub;
    PokemonView::Hub h;
    h.leader = snap_.party[0];
    h.hp = static_cast<uint16_t>(CurrentHp(h.leader));
    h.max_hp = MaxHp(h.leader);
    h.lifetime_minutes = snap_.state.lifetimeMinutes;
    h.banner = BannerText();
    h.badges = __builtin_popcount(snap_.state.battleProgress & 0xFFu);
    h.menu = {"Đội hình", "Pokédex", "Hộp PC", "Túi đồ", "Thách đấu", "Thẻ huấn luyện viên"};
    view_.ShowHub(h);
}

void PokemonApp::ShowNotice() {
    std::string text;
    for (uint8_t id = 1; id <= snap_.state.receivedItems.size(); ++id) {
        const int n = snap_.state.receivedItems[id - 1];
        // One run of text: many kinds of items still fit the message's lines.
        if (n > 0) text += (text.empty() ? "" : ", ") + ItemLabel(id) + " ×" + std::to_string(n);
    }
    screen_ = Screen::Message;
    message_next_ = Screen::Event; // then what waits, as the game goes on to its event screen
    clear_received_ = true;
    view_.ShowPrompt("Vật phẩm mới", 0, "Bạn nhận được vật phẩm", text, {"OK"}, false);
}

void PokemonApp::AfterMessage() {
    switch (message_next_) {
    case Screen::Bag: ShowBag(); break;
    case Screen::Settings: ShowSettings(); break;
    case Screen::Gyms: ShowGyms(); break;
    case Screen::Party: ShowParty(); break;
    case Screen::Choose: Open(); break;   // the first-companion screen, or the save just received
    case Screen::Event: ShowNext(); break;
    default: ShowHub(); break;
    }
}

void PokemonApp::Show(const std::string& title, const std::string& text, Screen next) {
    screen_ = Screen::Message;
    message_next_ = next;
    clear_received_ = false;
    view_.ShowPrompt(title, 0, title, text, {"OK"}, false); // a short heading, the message wrapped under it
}

void PokemonApp::ShowEvent() {
    if (!Refresh()) return;
    const PendingEvent* front = pendingEventFront(snap_.state);
    if (!front) {
        ShowHub();
        return;
    }
    screen_ = Screen::Event;
    const PendingEvent ev = *front;
    switch (ev.kind) {
    case PendingEventKind::Encounter: {
        const SpeciesData* s = speciesData(ev.speciesId);
        std::string text = "Cấp " + std::to_string(ev.level) + (s ? " · Hệ " + std::string(PokemonView::TypeName(s->primaryType)) : "");
        view_.ShowPrompt("Pokémon hoang dã", ev.speciesId, PokemonBattle::SpeciesName(ev.speciesId) + (ev.isShiny ? " (dị sắc)" : "") + " xuất hiện!",
                         text, {"Chiến đấu", "Bỏ qua"});
        break;
    }
    case PendingEventKind::Trainer:
        view_.ShowPrompt("Thách đấu", 0, std::string(PokemonBattle::TrainerClassName(static_cast<uint8_t>(ev.speciesId))) + " thách đấu!",
                         "Đội của họ khoảng cấp " + std::to_string(ev.level) + ". Thắng sẽ được kinh nghiệm và có thể nhận vật phẩm.",
                         {"Chiến đấu", "Từ chối"}, true, pokemon_art::ClassPath(static_cast<int>(ev.speciesId)));
        break;
    case PendingEventKind::Item:
        view_.ShowPrompt("Vật phẩm", 0, "Bạn tìm thấy vật phẩm!", "Đã cho vào túi đồ.", {"OK"});
        break;
    case PendingEventKind::Evolution: {
        PokemonRecord r{};
        // The event carries what it evolves into (queueEvolutionAfterLevelGain).
        const std::string target = speciesData(ev.speciesId) ? PokemonBattle::SpeciesName(ev.speciesId) : std::string();
        if (Game().readRecord(ev.recordId, r) == ServiceStatus::Ok) {
            view_.ShowPrompt("Tiến hóa", r.speciesId, NameOf(r) + " đang phát sáng!",
                             target.empty() ? "Cho tiến hóa chứ?" : "Cho tiến hóa thành " + target + "?", {"Tiến hóa", "Để sau"});
        } else {
            view_.ShowPrompt("Tiến hóa", 0, "Một Pokémon có thể tiến hóa!", "", {"Tiến hóa", "Để sau"});
        }
        break;
    }
    case PendingEventKind::MoveLearn:
        ShowMoveLearn();
        break;
    case PendingEventKind::None:
        ShowHub();
        break;
    }
}

void PokemonApp::ShowMoveLearn() {
    const PendingEvent* front = pendingEventFront(snap_.state);
    if (!front || front->kind != PendingEventKind::MoveLearn) {
        ShowHub();
        return;
    }
    screen_ = Screen::MoveLearn;
    PokemonRecord r{};
    Game().readRecord(front->recordId, r);
    const BattleRecordEntry e = MovesOf(r);
    const MoveData* learn = moveData(static_cast<uint8_t>(front->speciesId)); // the move id travels in speciesId
    std::vector<PokemonView::ListRow> rows;
    for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) { // row i is slot i
        const MoveData* m = moveData(e.moves[i]);
        if (!m) { // a move forgotten since the prompt came (Chiêu): the new one can take the free slot
            rows.push_back({"Học vào ô trống", "Không phải quên chiêu nào", {}, 0, -1, false, false});
            continue;
        }
        rows.push_back({"Quên " + std::string(m->name), std::string("Hệ ") + PokemonView::TypeName(m->type) + " · PP " + std::to_string(e.pp[i]), {}, 0, -1, false, false});
    }
    rows.push_back({"Không học chiêu mới", {}, {}, 0, -1, false, false});
    view_.ShowList(NameOf(r) + " muốn học " + (learn ? learn->name : "?"), rows, 0, 1,
                   "Chọn chiêu để quên, hoặc bỏ qua");
}

void PokemonApp::ResolveFrontEvent(int option) {
    const PendingEvent* front = pendingEventFront(snap_.state);
    if (!front) {
        ShowHub();
        return;
    }
    const PendingEvent ev = *front;
    uint32_t caught = 0;
    uint8_t reward = 0;
    ServiceStatus st = ServiceStatus::Ok;
    switch (ev.kind) {
    case PendingEventKind::Encounter:
        if (option == 0) {
            battle_ = std::make_unique<PokemonBattle>();
            if (!battle_->StartWild(ev)) {
                const std::string why = NoBattleText(*battle_);
                battle_.reset();
                view_.ShowError(why);
                return;
            }
            StartedBattle();
            return;
        }
        st = Game().resolveEncounter(EncounterChoice::Pass, caught);
        break;
    case PendingEventKind::Trainer:
        if (option == 0) {
            battle_ = std::make_unique<PokemonBattle>();
            if (!battle_->StartTrainer(ev)) {
                const std::string why = NoBattleText(*battle_);
                battle_.reset();
                view_.ShowError(why);
                return;
            }
            StartedBattle();
            return;
        }
        st = Game().resolveTrainer(false, reward);
        break;
    case PendingEventKind::Item: st = Game().acknowledgeItem(); break;
    case PendingEventKind::Evolution:
        st = Game().resolveEvolution(option == 0 ? EvolutionChoice::Evolve : EvolutionChoice::Cancel);
        break;
    case PendingEventKind::MoveLearn:
        st = Game().resolveMoveLearn(option >= 0 && option < static_cast<int>(BATTLE_MOVE_SLOTS) ? option : -1);
        break;
    case PendingEventKind::None: break;
    }
    if (st != ServiceStatus::Ok) {
        view_.ShowError("Không lưu được. Kiểm tra thẻ nhớ.");
        return;
    }
    ShowNext(); // the next event right away, as the game does
}

// ---- Lists: party, box, Pokédex, bag, gyms -------------------------------------------------

void PokemonApp::ShowParty() {
    if (!Refresh()) return;
    screen_ = Screen::Party;
    std::vector<PokemonView::ListRow> rows;
    for (int i = 0; i < snap_.partyCount; ++i) {
        const PokemonRecord& r = snap_.party[i];
        const int hp = CurrentHp(r), max_hp = MaxHp(r);
        rows.push_back({NameOf(r), "Cấp " + std::to_string(levelForXp(r.totalXp)) + " · HP " + std::to_string(hp) + "/" + std::to_string(max_hp),
                        i == 0 ? "Đầu đội" : "", r.speciesId, Permille(hp, max_hp), hp == 0, false});
    }
    view_.ShowList("Đội hình", rows, 0, 1, "Chạm một Pokémon để xem");
}

void PokemonApp::ShowSummary() {
    screen_ = Screen::Summary;
    view_.ShowSummary(SummaryOf(picked_, picked_in_party_));
}

void PokemonApp::ShowBox() {
    if (!Refresh()) return;
    screen_ = Screen::Box;
    box_total_ = snap_.ownedCount > snap_.partyCount ? snap_.ownedCount - snap_.partyCount : 0;
    const int pages = Pages(static_cast<int>(box_total_));
    page_ = std::clamp(page_, 0, pages - 1);
    std::array<PokemonRecord, PokemonView::kRowsPerPage> out{};
    size_t count = 0;
    box_page_.clear();
    const PcOrder order = prefs_.box_order == 1 ? PcOrder::PokedexNumber : prefs_.box_order == 2 ? PcOrder::Alphabetical : PcOrder::CatchDate;
    if (box_total_ > 0 && Game().readPcPage(order, static_cast<size_t>(page_) * PokemonView::kRowsPerPage, out, count) == ServiceStatus::Ok) {
        for (size_t i = 0; i < count; ++i) box_page_.push_back(out[i]);
    }
    std::vector<PokemonView::ListRow> rows;
    for (const PokemonRecord& r : box_page_) {
        const int hp = CurrentHp(r), max_hp = MaxHp(r);
        rows.push_back({NameOf(r), "Cấp " + std::to_string(levelForXp(r.totalXp)) + " · HP " + std::to_string(hp) + "/" + std::to_string(max_hp), "",
                        r.speciesId, Permille(hp, max_hp), false, false});
    }
    view_.ShowList("Hộp PC", rows, page_, pages,
                   std::string("Xếp theo ") + (prefs_.box_order == 1 ? "số Pokédex" : prefs_.box_order == 2 ? "tên" : "ngày bắt") +
                       " · đổi trong Cài đặt");
}

void PokemonApp::ShowDex() {
    if (!Refresh()) return;
    screen_ = Screen::Dex;
    const int pages = Pages(KANTO_SPECIES_COUNT);
    page_ = std::clamp(page_, 0, pages - 1);
    std::vector<PokemonView::ListRow> rows;
    for (int i = page_ * PokemonView::kRowsPerPage; i < std::min<int>(KANTO_SPECIES_COUNT, (page_ + 1) * PokemonView::kRowsPerPage); ++i) {
        const uint16_t id = static_cast<uint16_t>(i + 1);
        const bool seen = isSpeciesMarked(snap_.state.seenSpecies, id), caught = isSpeciesMarked(snap_.state.caughtSpecies, id);
        char num[8];
        std::snprintf(num, sizeof(num), "#%03u", static_cast<unsigned>(id));
        const SpeciesData* s = speciesData(id);
        rows.push_back({std::string(num) + "  " + (seen && s ? s->name : "???"),
                        seen && s ? std::string("Hệ ") + PokemonView::TypeName(s->primaryType) +
                                        (s->secondaryType != PokemonType::None ? std::string(" · ") + PokemonView::TypeName(s->secondaryType) : "")
                                  : "Chưa gặp",
                        "", seen ? id : uint16_t{0}, -1, !seen, caught});
    }
    view_.ShowList("Pokédex  " + std::to_string(countMarkedSpecies(snap_.state.caughtSpecies)) + "/151", rows, page_, pages,
                   "");
}

void PokemonApp::ShowDexDetail(uint16_t species) {
    dex_species_ = species;
    screen_ = Screen::DexDetail;
    const SpeciesData* s = speciesData(species);
    if (!s) return;
    std::string text = "Hệ " + std::string(PokemonView::TypeName(s->primaryType));
    if (s->secondaryType != PokemonType::None) text += " · " + std::string(PokemonView::TypeName(s->secondaryType));
    for (const EvolutionRule& r : evolutionsFor(species)) {
        text += "\nTiến hóa thành " + PokemonBattle::SpeciesName(r.targetSpeciesId) +
                (r.trigger == EvolutionTrigger::Level ? " ở cấp " + std::to_string(r.minimumLevel) : " bằng vật phẩm");
    }
    text += isSpeciesMarked(snap_.state.caughtSpecies, species) ? "\nBạn đã bắt được loài này." : "\nBạn chưa bắt được loài này.";
    char num[8];
    std::snprintf(num, sizeof(num), "#%03u", static_cast<unsigned>(species));
    view_.ShowPrompt("Pokédex", species, std::string(num) + "  " + s->name, text, {"Quay lại"}, true);
}

void PokemonApp::ShowBag() {
    if (!Refresh()) return;
    screen_ = Screen::Bag;
    bag_items_ = OwnedItems();
    const int pages = Pages(static_cast<int>(bag_items_.size()));
    page_ = std::clamp(page_, 0, pages - 1);
    std::vector<PokemonView::ListRow> rows;
    for (int i = page_ * PokemonView::kRowsPerPage; i < std::min<int>(static_cast<int>(bag_items_.size()), (page_ + 1) * PokemonView::kRowsPerPage); ++i) {
        const uint8_t id = bag_items_[i];
        const ItemData* d = itemData(id);
        std::string note;
        switch (d->category) {
        case ItemCategory::Ball: note = "Dùng khi bắt Pokémon"; break;
        case ItemCategory::Medicine: note = "Hồi phục"; break;
        case ItemCategory::StatusCure: note = "Chữa trạng thái"; break;
        case ItemCategory::Stone: note = "Tiến hóa"; break;
        case ItemCategory::Candy: note = "Lên một cấp"; break;
        case ItemCategory::PPRestore: note = "Hồi PP"; break;
        case ItemCategory::Machine: note = "Dạy chiêu"; break;
        case ItemCategory::PpUp: note = "Tăng PP tối đa"; break;
        case ItemCategory::BattleBoost: note = "Dùng trong trận"; break;
        case ItemCategory::Vitamin: note = "Tăng chỉ số"; break;
        }
        const bool usable = d->category != ItemCategory::Ball && d->category != ItemCategory::BattleBoost;
        rows.push_back({d->name, note, "×" + std::to_string(OwnedCount(id)), 0, -1, !usable, false});
    }
    view_.ShowList("Túi đồ", rows, page_, pages, "Chạm một vật phẩm để dùng");
}

void PokemonApp::ShowItemTarget() {
    if (!Refresh()) return;
    screen_ = Screen::ItemTarget;
    std::vector<PokemonView::ListRow> rows;
    for (int i = 0; i < snap_.partyCount; ++i) {
        const PokemonRecord& r = snap_.party[i];
        const int hp = CurrentHp(r), max_hp = MaxHp(r);
        rows.push_back({NameOf(r), "Cấp " + std::to_string(levelForXp(r.totalXp)) + " · HP " + std::to_string(hp) + "/" + std::to_string(max_hp),
                        "", r.speciesId, Permille(hp, max_hp), false, false});
    }
    view_.ShowList("Dùng " + ItemLabel(item_) + " cho ai?", rows, 0, 1, "Chọn một Pokémon trong đội");
}

void PokemonApp::ShowItemSlot() {
    screen_ = Screen::ItemSlot;
    const BattleRecordEntry e = MovesOf(picked_);
    std::vector<PokemonView::ListRow> rows;
    for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
        const MoveData* m = moveData(e.moves[i]);
        if (!m) continue;
        rows.push_back({m->name, std::string("Hệ ") + PokemonView::TypeName(m->type) + " · PP " + std::to_string(e.pp[i]) + "/" + std::to_string(maxPpFor(m->pp, e.ppUp[i])),
                        "", 0, -1, false, false});
    }
    view_.ShowList("Chọn chiêu", rows, 0, 1, "Dùng " + ItemLabel(item_) + " cho chiêu nào?");
}

void PokemonApp::ShowGyms() {
    if (!Refresh()) return;
    screen_ = Screen::Gyms;
    const int pages = Pages(GYM_COUNT);
    page_ = std::clamp(page_, 0, pages - 1);
    std::vector<PokemonView::ListRow> rows;
    for (int i = page_ * PokemonView::kRowsPerPage; i < std::min<int>(GYM_COUNT, (page_ + 1) * PokemonView::kRowsPerPage); ++i) {
        const uint8_t index = static_cast<uint8_t>(i + 1);
        const GymData* g = gymData(index);
        if (!g) continue;
        const GymProgress p = gymProgressFor(snap_.state.battleProgress, index);
        std::string note = g->badgeName[0] ? "Huy hiệu " + std::string(g->badgeName) : "Tứ Đại Thiên Vương";
        if (index == CHAMPION_GYM_INDEX) note = "Nhà vô địch";
        rows.push_back({g->leaderName, note,
                        p == GymProgress::Available ? "Thách đấu" : p == GymProgress::Locked ? "Khóa" : "Đã thắng", 0, -1,
                        p == GymProgress::Locked, p == GymProgress::Defeated});
    }
    view_.ShowList("Thách đấu", rows, page_, pages, "Thắng lần lượt từng người để mở khóa người kế tiếp");
}

// ---- Battle screens -----------------------------------------------------------------------------

void PokemonApp::StartedBattle() {
    bmenu_ = battle_->must_switch() ? BattleMenu::Switch : BattleMenu::Main;
    screen_ = Screen::Battle;
    ShowBattle(true);
}

PokemonView::Battle PokemonApp::BattleScreen() const {
    PokemonView::Battle b;
    auto fill = [](PokemonView::Fighter& f, const BattleCombatant& c) {
        f.species = c.speciesId;
        f.name = PokemonBattle::SpeciesName(c.speciesId);
        f.level = c.level;
        f.hp = c.currentHp;
        f.max_hp = c.maxHp;
        f.gender = c.gender;
        f.shiny = c.isShiny;
        f.status = StatusName(c.status);
    };
    fill(b.opponent, battle_->opponent());
    fill(b.player, battle_->player());
    if (battle_->kind() != PokemonBattle::Kind::Wild) b.opponent.name = battle_->TrainerName() + ": " + b.opponent.name;
    b.log = battle_->log();

    const bool wild = battle_->kind() == PokemonBattle::Kind::Wild;
    auto& bt = b.buttons;
    if (battle_->must_switch() || bmenu_ == BattleMenu::Switch) {
        b.menu_title = battle_->must_switch() ? "Chọn Pokémon tiếp theo" : "Đổi Pokémon";
        PokemonBattle& bb = *battle_;
        for (int slot : bb.SwitchTargets()) {
            const PokemonRecord& r = bb.snapshot().party[slot];
            const int hp = CurrentHp(r);
            bt.push_back({NameOf(r), "Cấp " + std::to_string(levelForXp(r.totalXp)) + " · HP " + std::to_string(hp) + "/" + std::to_string(MaxHp(r)), true});
        }
        b.back_button = !battle_->must_switch();
    } else if (bmenu_ == BattleMenu::Moves) {
        b.menu_title = "Chọn chiêu";
        for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
            const BattleMoveSlot& m = battle_->player().moves[i];
            const MoveData* d = moveData(m.moveId);
            if (!d) continue;
            bt.push_back({d->name, std::string(PokemonView::TypeName(d->type)) + " · PP " + std::to_string(m.currentPp) + "/" +
                                       std::to_string(maxPpFor(d->pp, battle_->player().ppUp[i])),
                          battle_->MoveUsable(static_cast<int>(i))});
        }
        b.back_button = true;
    } else if (bmenu_ == BattleMenu::Balls) {
        b.menu_title = "Chọn bóng";
        static const char* const kBalls[4] = {"Poké Ball", "Great Ball", "Ultra Ball", "Master Ball"};
        for (int i = 0; i < 4; ++i) {
            const int n = battle_->snapshot().state.bagCounts[i];
            bt.push_back({kBalls[i], "Còn " + std::to_string(n), n > 0});
        }
        b.back_button = true;
    } else if (bmenu_ == BattleMenu::Target) {
        b.menu_title = "Dùng " + ItemLabel(battle_item_) + " cho ai?";
        const PokemonSnapshot& sn = battle_->snapshot();
        for (int i = 0; i < sn.partyCount && i < 8; ++i) {
            const PokemonRecord& r = sn.party[i];
            const int hp = CurrentHp(r);
            bt.push_back({NameOf(r), hp == 0 ? "Đã gục" : "HP " + std::to_string(hp) + "/" + std::to_string(MaxHp(r)), true});
        }
        b.back_button = true;
    } else if (bmenu_ == BattleMenu::Slot) {
        b.menu_title = "Hồi PP cho chiêu nào?";
        const PokemonSnapshot& sn = battle_->snapshot();
        if (battle_target_ >= 0 && battle_target_ < sn.partyCount) {
            const BattleRecordEntry e = MovesOf(sn.party[battle_target_]);
            for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
                const MoveData* d = moveData(e.moves[i]);
                if (!d) continue;
                const int max_pp = maxPpFor(d->pp, e.ppUp[i]);
                bt.push_back({d->name, "PP " + std::to_string(e.pp[i]) + "/" + std::to_string(max_pp), e.pp[i] < max_pp});
            }
        }
        b.back_button = true;
    } else if (bmenu_ == BattleMenu::Bag) {
        b.menu_title = "Dùng vật phẩm";
        const ItemPage pg = PageOf(bag_items_.size(), battle_bag_page_, kBattleButtons);
        for (int k = pg.first; k < pg.first + pg.count; ++k) {
            const uint8_t id = bag_items_[k];
            bt.push_back({ItemLabel(id), "Còn " + std::to_string(OwnedCount(id)), true});
        }
        if (pg.pages > 1) {
            bt.push_back({"Trang sau", PageNote(pg), true});
        }
        if (bt.empty()) b.menu_title = "Không có vật phẩm dùng được";
        b.back_button = true;
    } else {
        const bool free = !battle_->Locked(); // locked into a move: only FIGHT goes on
        bt.push_back({"Chiến đấu", {}, true});
        if (wild) bt.push_back({"Bóng", {}, free});
        bt.push_back({"Túi", {}, free});
        bt.push_back({"Đổi", {}, free});
        bt.push_back({wild ? "Chạy" : "Bỏ cuộc", {}, free});
    }
    return b;
}

void PokemonApp::ShowBattle(bool full) {
    if (!battle_) return;
    view_.ShowBattle(BattleScreen(), full);
}

void PokemonApp::ShowBattleEnd() {
    if (!battle_) {
        ShowHub();
        return;
    }
    screen_ = Screen::BattleEnd;
    const char* heading = "Trận đấu kết thúc";
    uint16_t species = 0;
    switch (battle_->end()) {
    case PokemonBattle::End::Won: heading = "Chiến thắng!"; if (battle_->kind() == PokemonBattle::Kind::Wild) species = battle_->opponent().realSpeciesId(); break;
    case PokemonBattle::End::Caught: heading = "Bắt được rồi!"; species = battle_->opponent().realSpeciesId(); break;
    case PokemonBattle::End::Lost: heading = "Bạn đã thua"; break;
    case PokemonBattle::End::Ran: heading = "Đã chạy thoát"; break;
    case PokemonBattle::End::Passed: heading = "Rời khỏi trận"; break;
    case PokemonBattle::End::BoxFull: heading = "Hộp PC đã đầy"; break;
    case PokemonBattle::End::Error: heading = "Có lỗi"; break;
    case PokemonBattle::End::None: break;
    }
    std::string art;
    if (battle_->kind() == PokemonBattle::Kind::Gym) art = pokemon_art::TrainerPath(battle_->gym_index());
    else if (battle_->kind() == PokemonBattle::Kind::Trainer) art = pokemon_art::ClassPath(battle_->trainer_class());
    if (battle_->end() == PokemonBattle::End::Caught) {
        view_.ShowPrompt("Kết quả", species, heading, battle_->result_text() + "\nBạn có muốn đặt biệt danh không?",
                         {"Đặt biệt danh", "Giữ tên loài"}, false);
    } else {
        view_.ShowPrompt("Kết quả", species, heading, battle_->result_text(), {"Tiếp tục"}, false, art);
    }
}

void PokemonApp::LeaveBattle() {
    const bool gym = battle_ && battle_->kind() == PokemonBattle::Kind::Gym;
    const bool champion = gym && battle_->gym_index() == CHAMPION_GYM_INDEX && battle_->end() == PokemonBattle::End::Won;
    const int gym_page = gym ? (battle_->gym_index() - 1) / PokemonView::kRowsPerPage : 0;
    battle_.reset();
    if (champion) {
        ShowHof();
    } else if (gym) {
        page_ = gym_page; // the page with the gym just fought
        ShowGyms();
    } else {
        ShowNext(); // a wild Pokémon or a trainer: on to what else waits
    }
}

void PokemonApp::BattleMedicine(int target) {
    PokemonBattle& b = *battle_;
    if (target < 0 || target >= b.snapshot().partyCount) return;
    battle_target_ = target;
    if (restoresSingleMovePp(battle_item_)) { // an Ether: which move
        bmenu_ = BattleMenu::Slot;
        ShowBattle();
        return;
    }
    bmenu_ = BattleMenu::Main;
    if (!b.UseMedicine(battle_item_, target)) {
        ShowBattle();
        view_.ShowError("Không có tác dụng với Pokémon này.");
        return;
    }
    AfterBattleAction();
}

void PokemonApp::AfterBattleAction() {
    if (battle_->end() != PokemonBattle::End::None) {
        ShowBattleEnd();
        return;
    }
    bmenu_ = battle_->must_switch() ? BattleMenu::Switch : BattleMenu::Main;
    ShowBattle();
}

void PokemonApp::BattleTouch(const PokemonView::Hit& hit) {
    if (!battle_) return;
    if (hit.kind == PokemonView::Kind::kConfirm) { // the "Quay lại" strip
        bmenu_ = BattleMenu::Main;
        ShowBattle();
        return;
    }
    if (hit.kind != PokemonView::Kind::kOption) return;
    const bool wild = battle_->kind() == PokemonBattle::Kind::Wild;
    PokemonBattle& b = *battle_;
    if (b.must_switch() || bmenu_ == BattleMenu::Switch) {
        const std::vector<int> targets = b.SwitchTargets();
        if (hit.index < 0 || hit.index >= static_cast<int>(targets.size())) return;
        b.Switch(targets[hit.index]);
        AfterBattleAction();
        return;
    }
    switch (bmenu_) {
    case BattleMenu::Main: {
        // Buttons: Fight, [Balls], Bag, Switch, Run (wild) or Forfeit
        int i = hit.index;
        if (i != 0 && b.Locked()) { // charging, trapped, Bide or recharging: the move goes on
            view_.ShowError("Không thể làm việc khác lúc này. Hãy chọn Chiến đấu.");
            return;
        }
        if (i == 0) {
            // Recharging, in the middle of a move, or nothing usable (Struggle): no choice to make.
            const int forced = b.ForcedSlot();
            if (forced >= 0) {
                b.Fight(forced);
                PlayEffects();
                AfterBattleAction();
                return;
            }
            bmenu_ = BattleMenu::Moves;
            ShowBattle();
            return;
        }
        --i;
        if (wild) {
            if (i == 0) {
                const PokemonSnapshot& sn = b.snapshot();
                bool any = false;
                for (int k = 0; k < 4; ++k) any = any || sn.state.bagCounts[k] > 0;
                if (!any) {
                    view_.ShowError("Bạn không còn bóng nào.");
                    return;
                }
                if (catchBlockedByFullBox(sn.partyCount, sn.ownedCount)) { // the ball would be thrown for nothing
                    view_.ShowError("Đội hình và Hộp PC đều đầy. Hãy thả bớt Pokémon.");
                    return;
                }
                bmenu_ = BattleMenu::Balls;
                ShowBattle();
                return;
            }
            --i;
        }
        if (i == 0) { // bag
            Refresh();
            bag_items_.clear();
            for (uint8_t id : OwnedItems()) {
                const ItemData* d = itemData(id);
                // The game's battle bag (isBattleUsableCategory): no Candy, which would change the level mid-fight.
                if (d && (d->category == ItemCategory::Medicine || d->category == ItemCategory::StatusCure ||
                          d->category == ItemCategory::PPRestore || d->category == ItemCategory::BattleBoost)) {
                    bag_items_.push_back(id);
                }
            }
            battle_bag_page_ = 0;
            bmenu_ = BattleMenu::Bag;
            ShowBattle();
            return;
        }
        if (i == 1) { // switch
            if (b.SwitchTargets().empty()) return;
            bmenu_ = BattleMenu::Switch;
            ShowBattle();
            return;
        }
        if (i == 2) { // run, or give up a trainer or gym battle
            if (wild) b.Run();
            else b.Forfeit();
            AfterBattleAction();
        }
        return;
    }
    case BattleMenu::Moves: {
        int n = 0;
        for (size_t slot = 0; slot < BATTLE_MOVE_SLOTS; ++slot) {
            if (!moveData(b.player().moves[slot].moveId)) continue;
            if (n++ != hit.index) continue;
            if (!b.MoveUsable(static_cast<int>(slot))) return; // no PP, or disabled
            bmenu_ = BattleMenu::Main;
            b.Fight(static_cast<int>(slot));
            PlayEffects();
            AfterBattleAction();
            return;
        }
        return;
    }
    case BattleMenu::Balls:
        if (hit.index < 0 || hit.index > 3 || b.snapshot().state.bagCounts[hit.index] == 0) return;
        bmenu_ = BattleMenu::Main;
        b.Throw(static_cast<BallKind>(hit.index));
        AfterBattleAction();
        return;
    case BattleMenu::Bag: {
        const ItemPage pg = PageOf(bag_items_.size(), battle_bag_page_, kBattleButtons);
        if (pg.pages > 1 && hit.index == pg.count) { // the page button, after the page's items
            battle_bag_page_ = (pg.index + 1) % pg.pages;
            ShowBattle();
            return;
        }
        if (hit.index < 0 || hit.index >= pg.count) return;
        const uint8_t id = bag_items_[pg.first + hit.index];
        const ItemData* d = itemData(id);
        bool used = false;
        if (d && d->category == ItemCategory::BattleBoost) {
            used = b.UseBoost(id);
        } else if (b.snapshot().partyCount > 1) { // the fighter or another one: ask
            battle_item_ = id;
            bmenu_ = BattleMenu::Target;
            ShowBattle();
            return;
        } else {
            battle_item_ = id;
            BattleMedicine(b.party_slot());
            return;
        }
        bmenu_ = BattleMenu::Main;
        if (!used) {
            ShowBattle();
            view_.ShowError("Không dùng được lúc này.");
            return;
        }
        AfterBattleAction();
        return;
    }
    case BattleMenu::Target:
        if (hit.index < 0 || hit.index >= b.snapshot().partyCount) return;
        BattleMedicine(hit.index);
        return;
    case BattleMenu::Slot: {
        // The rows are the target's moves, empty slots skipped: back to the slot number.
        const BattleRecordEntry e = MovesOf(b.snapshot().party[battle_target_]);
        int n = 0;
        for (size_t slot = 0; slot < BATTLE_MOVE_SLOTS; ++slot) {
            if (!moveData(e.moves[slot])) continue;
            if (n++ != hit.index) continue;
            bmenu_ = BattleMenu::Main;
            if (!b.UseMedicine(battle_item_, battle_target_, static_cast<int>(slot))) {
                ShowBattle();
                view_.ShowError("Chiêu này không cần hồi PP.");
                return;
            }
            AfterBattleAction();
            return;
        }
        return;
    }
    case BattleMenu::Switch: return;
    }
}

// ---- Using items, the summary's buttons ----------------------------------------------------

void PokemonApp::UseItem(uint8_t item_id, uint32_t record_id, int slot) {
    const ItemData* d = itemData(item_id);
    if (!d) return;
    PokemonRecord r{};
    Game().readRecord(record_id, r);
    const std::string who = NameOf(r), what = ItemLabel(item_id);
    bool ok = false;
    std::string extra;
    switch (d->category) {
    case ItemCategory::Stone:
    {
        ok = Game().useEvolutionItem(record_id, static_cast<EvolutionItem>(item_id)) == ServiceStatus::Ok;
        PokemonRecord now{}; // a stone evolves it at once
        const bool read = ok && Game().readRecord(record_id, now) == ServiceStatus::Ok;
        extra = ok ? who + " đã tiến hóa" + (read ? " thành " + PokemonBattle::SpeciesName(now.speciesId) : std::string()) + "!"
                   : who + " không phản ứng với " + what + ".";
        break;
    }
    case ItemCategory::Medicine:
    case ItemCategory::StatusCure:
    case ItemCategory::Candy:
    case ItemCategory::PPRestore:
        ok = Game().useConsumableAndConsumeItem(record_id, item_id, ConsumableUse{slot, false}) == UseConsumableOutcome::Applied;
        extra = ok ? "Đã dùng " + what + " cho " + who + "." : what + " không có tác dụng với " + who + " lúc này.";
        break;
    case ItemCategory::Machine: {
        const TeachMoveOutcome out = Game().teachMoveAndConsumeItem(record_id, d->teachesMoveId, item_id, slot);
        if (out == TeachMoveOutcome::MovesetFull) {
            picked_ = r;
            screen_ = Screen::ItemSlot;
            ShowItemSlot();
            return;
        }
        ok = out == TeachMoveOutcome::Learned;
        extra = ok ? who + " đã học được chiêu mới." : out == TeachMoveOutcome::AlreadyKnown ? who + " đã biết chiêu này rồi."
                : out == TeachMoveOutcome::Incompatible ? who + " không thể học chiêu này." : "Không dùng được.";
        break;
    }
    case ItemCategory::PpUp: {
        const ServiceStatus st = Game().usePpUp(record_id, static_cast<uint8_t>(slot));
        ok = st == ServiceStatus::Ok;
        extra = ok ? "PP tối đa của chiêu đã tăng."
                   : st == ServiceStatus::NotApplicable ? "Chiêu này không thể tăng thêm PP." : "Không lưu được. Kiểm tra thẻ nhớ.";
        break;
    }
    case ItemCategory::Vitamin: {
        const ServiceStatus st = Game().useVitamin(record_id, item_id);
        ok = st == ServiceStatus::Ok;
        extra = ok ? "Chỉ số của " + who + " đã tăng."
                   : st == ServiceStatus::NotApplicable ? who + " không thể dùng thêm " + what + "." : "Không lưu được. Kiểm tra thẻ nhớ.";
        break;
    }
    default:
        extra = "Vật phẩm này chỉ dùng trong trận đấu.";
        break;
    }
    Refresh();
    Show(ok ? "Đã dùng" : "Không dùng được", extra, Screen::Bag);
}

void PokemonApp::SummaryButton(int index) {
    // Re-derive the button's meaning from the labels shown.
    const PokemonView::Summary s = SummaryOf(picked_, picked_in_party_);
    if (index < 0 || index >= static_cast<int>(s.buttons.size())) return;
    const std::string& label = s.buttons[index];
    PokemonService& g = Game();
    if (label == "Đổi vị trí") {
        ShowPartyMove();
    } else if (label.rfind("Hỏi tiến hóa", 0) == 0) { // the evolution prompts of this one, on or off
        const bool enabled = (picked_.flags & recordFlag(RecordFlag::EvolutionPromptsDisabled)) == 0;
        if (g.setEvolutionPrompts(picked_.recordId, !enabled) != ServiceStatus::Ok) {
            view_.ShowError("Không lưu được. Kiểm tra thẻ nhớ.");
            return;
        }
        Refresh();
        g.readRecord(picked_.recordId, picked_);
        ShowSummary();
    } else if (label == "Gửi vào hộp PC") {
        const ServiceStatus st = g.depositPokemon(picked_.recordId);
        if (st == ServiceStatus::Ok) ShowParty();
        else view_.ShowError(st == ServiceStatus::LastPokemon ? "Không thể gửi Pokémon cuối cùng."
                             : st == ServiceStatus::BoxFull ? "Hộp PC đã đầy."
                                                            : "Không gửi được.");
    } else if (label == "Đưa vào đội") {
        const ServiceStatus st = g.withdrawPokemon(picked_.recordId);
        if (st == ServiceStatus::Ok) ShowBox(); // the same page, clamped
        else view_.ShowError(st == ServiceStatus::PartyFull ? "Đội hình đã đầy (6 Pokémon)." : "Không đưa vào được.");
    } else if (label == "Thả đi") {
        screen_ = Screen::ReleaseAsk;
        view_.ShowPrompt("Thả đi", picked_.speciesId, "Thả " + NameOf(picked_) + "?",
                         "Pokémon được thả sẽ không quay lại. Pokédex vẫn giữ ghi nhận.", {"Giữ lại", "Thả đi"});
    } else if (label == "Tiến hóa") {
        const EvolutionRule* rule = levelEvolutionAvailable(picked_);
        screen_ = Screen::EvolveAsk;
        view_.ShowPrompt("Tiến hóa", picked_.speciesId, NameOf(picked_) + " có thể tiến hóa",
                         rule ? "Cho tiến hóa thành " + PokemonBattle::SpeciesName(rule->targetSpeciesId) + "?" : "Cho tiến hóa chứ?",
                         {"Tiến hóa", "Để sau"});
    } else if (label == "Chiêu") {
        ShowMoveset();
    } else if (label == "Đổi tên") {
        host_.PokemonType("Đổi tên", "Tên mới cho " + PokemonBattle::SpeciesName(picked_.speciesId) + " (để trống: tên loài)", "",
                          [this](bool save, const std::string& text) {
                              if (save) {
                                  if (text.size() > kNicknameBytes) {
                                      ShowSummary();
                                      view_.ShowError(kNicknameTooLong);
                                      return;
                                  }
                                  const bool ok = Game().renamePokemon(picked_.recordId, text) == ServiceStatus::Ok;
                                  Refresh();
                                  Game().readRecord(picked_.recordId, picked_);
                                  ShowSummary();
                                  if (!ok) view_.ShowError("Không đổi tên được. Kiểm tra thẻ nhớ.");
                                  return;
                              }
                              ShowSummary();
                          });
    }
}

// ---- First companion ----------------------------------------------------------------------------

void PokemonApp::CreateStarter(const std::string& nickname) {
    const SpeciesData* s = speciesData(species_);
    // No nickname is saved as "" (like the game): the name then follows the species when it evolves.
    const std::string& name = nickname;
    if (name.size() > kNicknameBytes) {
        screen_ = Screen::Nick;
        view_.ShowNickAsk(species_, gender_);
        view_.ShowError(std::string(kNicknameTooLong) + " Hãy chọn tên ngắn hơn.");
        return;
    }
    if (!s || Game().createStarter(species_, gender_, name) != ServiceStatus::Ok) {
        screen_ = Screen::Nick;
        view_.ShowNickAsk(species_, gender_);
        view_.ShowError("Không lưu được lựa chọn. Kiểm tra thẻ nhớ.");
        return;
    }
    ShowHub();
}

// ---- Touch and back ---------------------------------------------------------------------------

void PokemonApp::PageBy(int delta) {
    page_ = std::max(0, page_ + delta);
    switch (screen_) {
    case Screen::Box: ShowBox(); break;
    case Screen::Dex: ShowDex(); break;
    case Screen::Bag: ShowBag(); break;
    case Screen::Gyms: ShowGyms(); break;
    default: break;
    }
}

void PokemonApp::Back() {
    if (closed_) return;
    switch (screen_) {
    case Screen::Nick: screen_ = Screen::Gender; view_.ShowGender(species_); break;
    case Screen::Gender: ShowChoose(); break;
    case Screen::PartyMove: ShowSummary(); break;
    case Screen::Choose:
    case Screen::SaveError:
    case Screen::Hub: host_.PokemonExit(); break;
    case Screen::Party:
    case Screen::Dex:
    case Screen::Bag:
    case Screen::Box:
    case Screen::Gyms:
    case Screen::Event:
    case Screen::MoveLearn: page_ = 0; ShowHub(); break;
    case Screen::Message:
        if (clear_received_) { // the items notice: seen, even if left with BOOT
            ClearReceived();
            clear_received_ = false;
        }
        AfterMessage();
        break;
    case Screen::Summary:
        if (summary_from_ == Screen::Box) ShowBox(); // the page it was opened from
        else if (summary_from_ == Screen::Hub) ShowHub(); // opened from the companion on the main screen
        else ShowParty();
        break;
    case Screen::DexDetail: ShowDex(); break;
    case Screen::ReleaseAsk:
    case Screen::EvolveAsk: ShowSummary(); break;
    case Screen::Moveset: ShowSummary(); break;
    case Screen::MovePick: ShowMoveset(); break;
    case Screen::ItemTarget: ShowBag(); break;
    case Screen::ItemSlot: ShowBag(); break;
    case Screen::GymAsk: ShowGyms(); break;
    case Screen::Card: ShowHub(); break;
    case Screen::Hof:
    case Screen::Settings: ShowCard(); break;
    case Screen::Reset1:
    case Screen::Reset2: ShowSettings(); break;
    case Screen::ImportAsk:
        if (import_from_choose_) Open(); // the first-companion screen, or the save error again
        else ShowSettings();
        break;
    case Screen::Battle:
        if (bmenu_ != BattleMenu::Main && battle_ && !battle_->must_switch()) { bmenu_ = BattleMenu::Main; ShowBattle(); }
        break; // no leaving a fight with the back key: Run is the way out
    case Screen::BattleEnd: LeaveBattle(); break;
    }
}

void PokemonApp::Touch(int x, int y, Gesture g) {
    if (closed_) return;
    const bool pageable = screen_ == Screen::Box || screen_ == Screen::Dex || screen_ == Screen::Bag || screen_ == Screen::Gyms;
    if (pageable && (g == Gesture::kSwipeLeft || g == Gesture::kSwipeRight)) {
        PageBy(g == Gesture::kSwipeLeft ? 1 : -1);
        return;
    }
    if (g != Gesture::kTap) return;
    const PokemonView::Hit hit = view_.HitTest(x, y);
    if (hit.kind == PokemonView::Kind::kBack) {
        Back();
        return;
    }
    switch (screen_) {
    case Screen::Choose:
        if (hit.kind == PokemonView::Kind::kCard) {
            starter_sel_ = hit.index;
            view_.ShowChoose(starter_sel_, false, pokemon_art::FileExists(std::string(METALIO_SD_MOUNT) + kSaveFile));
        } else if (hit.kind == PokemonView::Kind::kOption) { // a save from another reader, before any starter
            AskImport(true);
        } else if (hit.kind == PokemonView::Kind::kConfirm && starter_sel_ >= 0) {
            species_ = PokemonView::kStarters[starter_sel_];
            screen_ = Screen::Gender;
            view_.ShowGender(species_);
        }
        return;
    case Screen::Gender:
        if (hit.kind != PokemonView::Kind::kOption) return;
        gender_ = hit.index == 0 ? Gender::Male : Gender::Female;
        screen_ = Screen::Nick;
        view_.ShowNickAsk(species_, gender_);
        return;
    case Screen::Nick:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (hit.index == 1) {
            CreateStarter("");
            return;
        }
        host_.PokemonType("Biệt danh", std::string("Đặt tên cho ") + PokemonBattle::SpeciesName(species_) + " (để trống: giữ tên loài)", "",
                          [this](bool save, const std::string& text) {
                              if (save) {
                                  CreateStarter(text);
                              } else {
                                  screen_ = Screen::Nick;
                                  view_.ShowNickAsk(species_, gender_);
                              }
                          });
        return;
    case Screen::Hub:
        if (hit.kind == PokemonView::Kind::kConfirm) { // the banner
            ShowEvent();
        } else if (hit.kind == PokemonView::Kind::kCard) { // the companion
            picked_ = snap_.party[0];
            picked_in_party_ = true;
            summary_from_ = Screen::Hub;
            ShowSummary();
        } else if (hit.kind == PokemonView::Kind::kRow) {
            page_ = 0;
            switch (hit.index) {
            case 0: ShowParty(); break;
            case 1: ShowDex(); break;
            case 2: ShowBox(); break;
            case 3: ShowBag(); break;
            case 4: ShowGyms(); break;
            case 5: ShowCard(); break;
            }
        }
        return;
    case Screen::Event:
        if (hit.kind == PokemonView::Kind::kOption) ResolveFrontEvent(hit.index);
        return;
    case Screen::MoveLearn:
        if (hit.kind == PokemonView::Kind::kRow) {
            // Rows 0..3 are the move slots (an empty one too: the service fills the first gap), then "keep them all".
            ResolveFrontEvent(hit.index < static_cast<int>(BATTLE_MOVE_SLOTS) ? hit.index : -1);
        }
        return;
    case Screen::Message:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (clear_received_) {
            ClearReceived();
            clear_received_ = false;
        }
        AfterMessage();
        return;
    case Screen::Party:
        if (hit.kind == PokemonView::Kind::kRow && hit.index < snap_.partyCount) {
            picked_ = snap_.party[hit.index];
            picked_in_party_ = true;
            summary_from_ = Screen::Party;
            ShowSummary();
        }
        return;
    case Screen::Box:
        if (hit.kind == PokemonView::Kind::kRow && hit.index < static_cast<int>(box_page_.size())) {
            picked_ = box_page_[hit.index];
            picked_in_party_ = false;
            summary_from_ = Screen::Box;
            ShowSummary();
        }
        return;
    case Screen::Summary:
        if (hit.kind == PokemonView::Kind::kOption) SummaryButton(hit.index);
        return;
    case Screen::PartyMove: {
        if (hit.kind != PokemonView::Kind::kRow || hit.index >= snap_.partyCount) return;
        int from = 0;
        while (from < snap_.partyCount && snap_.party[from].recordId != picked_.recordId) ++from;
        if (from >= snap_.partyCount) { ShowParty(); return; }
        if (hit.index == from) { ShowSummary(); return; }
        if (Game().movePartyMember(static_cast<uint8_t>(from), static_cast<uint8_t>(hit.index)) != ServiceStatus::Ok) {
            view_.ShowError("Không đổi được. Kiểm tra thẻ nhớ.");
            return;
        }
        ShowParty();
        return;
    }
    case Screen::ReleaseAsk:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (hit.index == 1) {
            const ServiceStatus st = Game().releasePokemon(picked_.recordId);
            if (st == ServiceStatus::Ok) {
                ShowBox(); // the same page (clamped when it was the last one there)
            } else {
                ShowSummary();
                view_.ShowError(st == ServiceStatus::NotApplicable ? "Không thể thả Pokémon này." : "Không thả được. Kiểm tra thẻ nhớ.");
            }
        } else {
            ShowSummary();
        }
        return;
    case Screen::EvolveAsk:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (hit.index == 0) {
            if (Game().evolveNow(picked_.recordId) == ServiceStatus::Ok) {
                Refresh();
                Game().readRecord(picked_.recordId, picked_);
                ShowSummary();
            } else {
                ShowSummary();
                view_.ShowError("Chưa thể tiến hóa.");
            }
        } else {
            ShowSummary();
        }
        return;
    case Screen::Moveset:
        if (hit.kind == PokemonView::Kind::kRow && hit.index >= 0 && hit.index < static_cast<int>(BATTLE_MOVE_SLOTS)) {
            moveset_slot_ = hit.index;
            pick_page_ = 0;
            ShowMovePick();
        }
        return;
    case Screen::MovePick:
        if (hit.kind == PokemonView::Kind::kRow) {
            // The rows as ShowMovePick pages them: the moves, then "Quên chiêu này" when the slot holds one.
            const bool forget = MovesOf(picked_).moves[moveset_slot_] != 0;
            const ItemPage pg = PageOf(pick_moves_.size() + (forget ? 1 : 0), pick_page_, PokemonView::kRowsPerPage);
            if (pg.pages > 1 && hit.index == pg.count) { // "Trang sau"
                pick_page_ = (pg.index + 1) % pg.pages;
                ShowMovePick();
                return;
            }
            if (hit.index < 0 || hit.index >= pg.count) return;
            const size_t k = static_cast<size_t>(pg.first + hit.index);
            if (k < pick_moves_.size()) {
                if (Game().learnMoveIntoSlot(picked_.recordId, static_cast<uint8_t>(moveset_slot_), pick_moves_[k]) == ServiceStatus::Ok) {
                    ShowMoveset();
                } else {
                    view_.ShowError("Không học được chiêu này.");
                }
            } else if (Game().forgetMove(picked_.recordId, static_cast<uint8_t>(moveset_slot_)) == ServiceStatus::Ok) {
                ShowMoveset();
            } else {
                view_.ShowError("Không thể quên chiêu cuối cùng.");
            }
        }
        return;
    case Screen::Dex:
        if (hit.kind == PokemonView::Kind::kRow) {
            const int id = page_ * PokemonView::kRowsPerPage + hit.index + 1;
            if (id >= 1 && id <= KANTO_SPECIES_COUNT && isSpeciesMarked(snap_.state.seenSpecies, static_cast<uint16_t>(id))) {
                ShowDexDetail(static_cast<uint16_t>(id));
            }
        }
        return;
    case Screen::DexDetail:
        if (hit.kind == PokemonView::Kind::kOption) ShowDex();
        return;
    case Screen::Bag:
        if (hit.kind == PokemonView::Kind::kRow) {
            const int i = page_ * PokemonView::kRowsPerPage + hit.index;
            if (i < 0 || i >= static_cast<int>(bag_items_.size())) return;
            const ItemData* d = itemData(bag_items_[i]);
            if (!d || d->category == ItemCategory::Ball || d->category == ItemCategory::BattleBoost) {
                Show("Chưa dùng được", "Vật phẩm này chỉ dùng trong trận đấu.", Screen::Bag);
                return;
            }
            item_ = bag_items_[i];
            ShowItemTarget();
        }
        return;
    case Screen::ItemTarget:
        if (hit.kind == PokemonView::Kind::kRow && hit.index < snap_.partyCount) {
            picked_ = snap_.party[hit.index];
            const ItemData* d = itemData(item_);
            if (d && (d->category == ItemCategory::PpUp || (d->category == ItemCategory::PPRestore && restoresSingleMovePp(item_)))) {
                ShowItemSlot();
            } else {
                UseItem(item_, picked_.recordId, -1);
            }
        }
        return;
    case Screen::ItemSlot:
        if (hit.kind == PokemonView::Kind::kRow) {
            const BattleRecordEntry e = MovesOf(picked_);
            int n = 0;
            for (size_t slot = 0; slot < BATTLE_MOVE_SLOTS; ++slot) {
                if (!moveData(e.moves[slot])) continue;
                if (n++ == hit.index) {
                    UseItem(item_, picked_.recordId, static_cast<int>(slot));
                    return;
                }
            }
        }
        return;
    case Screen::Gyms:
        if (hit.kind == PokemonView::Kind::kRow) {
            const uint8_t index = static_cast<uint8_t>(page_ * PokemonView::kRowsPerPage + hit.index + 1);
            const GymData* gd = gymData(index);
            if (!gd) return;
            if (gymProgressFor(snap_.state.battleProgress, index) != GymProgress::Available) {
                Show("Chưa thể thách đấu", gymProgressFor(snap_.state.battleProgress, index) == GymProgress::Locked
                                              ? "Hãy thắng những người trước đó trước."
                                              : "Bạn đã thắng người này rồi.",
                     Screen::Gyms);
                return;
            }
            gym_ = index;
            screen_ = Screen::GymAsk;
            view_.ShowPrompt("Thách đấu", 0, std::string("Thách đấu ") + gd->leaderName + "?",
                             "Trận đấu dùng đội hình của bạn. Thua thì không mất gì, chỉ cần luyện thêm.",
                             {"Thách đấu", "Để sau"}, true, pokemon_art::TrainerPath(index));
        }
        return;
    case Screen::GymAsk:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (hit.index == 1) {
            ShowGyms();
            return;
        }
        battle_ = std::make_unique<PokemonBattle>();
        if (!battle_->StartGym(gym_)) {
            const std::string why = NoBattleText(*battle_);
            battle_.reset();
            ShowGyms();
            view_.ShowError(why);
            return;
        }
        StartedBattle();
        return;
    case Screen::Card:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (Game().peekHallOfFame().cleared && hit.index == 0) {
            ShowHof();
        } else {
            ShowSettings();
        }
        return;
    case Screen::Hof:
        return;
    case Screen::SaveError:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (error_offers_import_ && hit.index == 0) AskImport(true); // installed: Open() reads it; failed: back here
        else host_.PokemonExit();
        return;
    case Screen::Settings:
        if (hit.kind != PokemonView::Kind::kRow) return;
        if (hit.index <= 2) { // the toggles, and the box's order (in turn: catch date, Pokédex number, name)
            Prefs next = prefs_;
            if (hit.index == 0) next.home = !next.home;
            else if (hit.index == 1) next.effects = !next.effects;
            else next.box_order = (next.box_order + 1) % 3;
            if (!SavePrefs(next)) {
                view_.ShowError("Không lưu được. Kiểm tra thẻ nhớ.");
                return;
            }
            prefs_ = next;
            ShowSettings();
        } else if (hit.index == 3) {
            uint32_t bytes = 0;
            if (exportSaveBundle(kSaveFile, bytes)) {
                Show("Đã xuất save", "Đã lưu " + std::to_string((bytes + 1023) / 1024) +
                                         " KB vào tệp pokemon-save.bin ở gốc thẻ nhớ. Chép tệp này sang máy khác (USB hoặc Wi-Fi), "
                                         "đặt vào gốc thẻ của máy đó rồi chọn Nhập save.",
                     Screen::Settings);
            } else {
                Show("Không xuất được", "Chưa có save, hoặc không ghi được vào thẻ nhớ.", Screen::Settings);
            }
        } else if (hit.index == 4) {
            AskImport(false);
        } else if (hit.index == 5) {
            screen_ = Screen::Reset1;
            view_.ShowPrompt("Đặt lại tiến trình", 0, "Đặt lại tiến trình?", "Toàn bộ Pokémon, vật phẩm và huy hiệu sẽ bị xóa.",
                             {"Hủy", "Tiếp tục"});
        }
        return;
    case Screen::ImportAsk: {
        if (hit.kind != PokemonView::Kind::kOption) return;
        const Screen back = import_from_choose_ ? Screen::Choose : Screen::Settings;
        if (hit.index == 0) {
            if (import_from_choose_) Open(); // the first-companion screen, or the save error again
            else ShowSettings();
            return;
        }
        const ImportResult r = importSaveBundle(kSaveFile);
        if (r == ImportResult::Ok) {
            Show("Đã nhập save",
                 import_from_choose_ ? "Save từ tệp pokemon-save.bin đã được cài."
                                     : "Save từ tệp pokemon-save.bin đã được cài. Save cũ nằm trong .inkdesk/pokemon/pokemon-backup.",
                 Screen::Choose); // Open(): the main screen of the save just received
        } else {
            Show("Không nhập được",
                 r == ImportResult::Unsupported ? "Tệp này từ phiên bản game khác, chưa đọc được."
                 : r == ImportResult::Corrupt   ? "Tệp bị hỏng hoặc không phải save Pokémon."
                 : r == ImportResult::Missing   ? "Không thấy tệp pokemon-save.bin ở gốc thẻ nhớ."
                                                : "Không đọc hoặc ghi được thẻ nhớ.",
                 back);
        }
        return;
    }
    case Screen::Reset1:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (hit.index == 0) {
            ShowSettings();
        } else {
            screen_ = Screen::Reset2;
            view_.ShowPrompt("Đặt lại tiến trình", 0, "Xóa tất cả?", "Việc này không thể hoàn tác. Bạn sẽ chọn lại Pokémon khởi đầu.",
                             {"Hủy", "Xóa tất cả"});
        }
        return;
    case Screen::Reset2:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (hit.index == 0) {
            ShowSettings();
        } else if (Game().reset() == ServiceStatus::Ok) {
            starter_sel_ = -1;
            Open(); // as the game does: straight to choosing a first companion again
        } else {
            ShowCard();
            view_.ShowError("Không đặt lại được. Kiểm tra thẻ nhớ.");
        }
        return;
    case Screen::Battle:
        BattleTouch(hit);
        return;
    case Screen::BattleEnd:
        if (hit.kind != PokemonView::Kind::kOption) return;
        if (battle_ && battle_->end() == PokemonBattle::End::Caught && hit.index == 0) {
            const uint32_t record = battle_->caught_record();
            const std::string species = PokemonBattle::SpeciesName(battle_->opponent().realSpeciesId());
            host_.PokemonType("Biệt danh", "Đặt tên cho " + species + " (để trống: giữ tên loài)", "",
                              [this, record](bool save, const std::string& text) {
                                  bool named = true;
                                  if (save && !text.empty()) {
                                      if (text.size() > kNicknameBytes) {
                                          ShowBattleEnd();
                                          view_.ShowError(kNicknameTooLong);
                                          return;
                                      }
                                      named = Game().renamePokemon(record, text) == ServiceStatus::Ok;
                                  }
                                  LeaveBattle();
                                  if (!named) view_.ShowError("Không đặt được biệt danh. Kiểm tra thẻ nhớ.");
                              });
            return;
        }
        LeaveBattle();
        return;
    }
}

// ---- Trainer card, Hall of Fame, resetting the save ---------------------------------------

void PokemonApp::ShowCard() {
    if (!Refresh() || snap_.partyCount == 0) {
        Open();
        return;
    }
    screen_ = Screen::Card;
    PokemonView::Card c;
    c.leader = snap_.party[0];
    c.lifetime_minutes = snap_.state.lifetimeMinutes;
    c.progress = snap_.state.battleProgress;
    for (uint8_t b : snap_.state.seenSpecies) c.seen += __builtin_popcount(b);
    for (uint8_t b : snap_.state.caughtSpecies) c.caught += __builtin_popcount(b);
    c.owned = snap_.ownedCount;
    if (Game().peekHallOfFame().cleared) c.buttons.push_back("Đại sảnh Danh vọng");
    c.buttons.push_back("Cài đặt");
    view_.ShowCard(c);
}

void PokemonApp::ShowHof() {
    screen_ = Screen::Hof;
    const HallOfFameState hof = Game().peekHallOfFame();
    std::vector<PokemonView::ListRow> rows;
    for (const HallOfFameMember& m : hof.members) {
        if (m.speciesId == 0) continue;
        const std::string nick = m.nickname[0] ? std::string(m.nickname.data(), strnlen(m.nickname.data(), m.nickname.size()))
                                                : PokemonBattle::SpeciesName(m.speciesId);
        rows.push_back({nick, "Cấp " + std::to_string(m.level) + (m.shiny ? " · dị sắc" : "") +
                                  (m.gender == Gender::Male ? " · đực" : m.gender == Gender::Female ? " · cái" : ""),
                        "", m.speciesId, -1, false, true});
    }
    view_.ShowList("Đại sảnh Danh vọng", rows, 0, 1,
                   hof.cleared ? "Đội hình khi bạn trở thành Nhà vô địch, sau " + std::to_string(hof.lifetimeMinutesAtClear / 60) + " giờ đọc"
                               : "Hãy đánh bại Nhà vô địch để ghi tên vào đây");
}

// ---- A Pokémon's moves: relearn or forget ---------------------------------------------------

// The moves it could learn by its level and does not know now (what the game lets you relearn).
std::vector<uint8_t> PokemonApp::Learnable(const PokemonRecord& r) const {
    const BattleRecordEntry e = MovesOf(r);
    const uint8_t level = levelForXp(r.totalXp);
    std::vector<uint8_t> out;
    for (const LearnsetEntry& l : learnsetFor(r.speciesId)) {
        if (l.level > level) continue;
        bool known = false;
        for (uint8_t m : e.moves) known = known || m == l.moveId;
        if (!known && std::find(out.begin(), out.end(), l.moveId) == out.end()) out.push_back(l.moveId);
    }
    return out;
}

void PokemonApp::ShowMoveset() {
    screen_ = Screen::Moveset;
    const BattleRecordEntry e = MovesOf(picked_);
    std::vector<PokemonView::ListRow> rows;
    for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
        const MoveData* m = moveData(e.moves[i]);
        if (m) {
            rows.push_back({m->name,
                            std::string("Hệ ") + PokemonView::TypeName(m->type) + (m->power ? " · sức mạnh " + std::to_string(m->power) : "") +
                                " · PP " + std::to_string(e.pp[i]) + "/" + std::to_string(maxPpFor(m->pp, e.ppUp[i])),
                            "", 0, -1, false, false});
        } else {
            rows.push_back({"(trống)", "Chạm để học một chiêu", "", 0, -1, true, false});
        }
    }
    view_.ShowList("Chiêu của " + NameOf(picked_), rows, 0, 1, "Chạm một ô để đổi chiêu");
}

void PokemonApp::ShowMovePick() {
    screen_ = Screen::MovePick;
    pick_moves_ = Learnable(picked_);
    pick_moves_.erase(std::remove_if(pick_moves_.begin(), pick_moves_.end(), [](uint8_t id) { return !moveData(id); }),
                      pick_moves_.end()); // a row for each, so a row's index is its move
    const BattleRecordEntry e = MovesOf(picked_);
    const bool forget = e.moves[moveset_slot_] != 0;
    // More rows than a screen holds (a Pokémon taught TMs can have 10 to relearn): pages, "Trang sau" last.
    const ItemPage pg = PageOf(pick_moves_.size() + (forget ? 1 : 0), pick_page_, PokemonView::kRowsPerPage);
    std::vector<PokemonView::ListRow> rows;
    for (int k = pg.first; k < pg.first + pg.count; ++k) {
        if (k == static_cast<int>(pick_moves_.size())) {
            rows.push_back({"Quên chiêu này", "Để trống ô này", "", 0, -1, false, false});
            continue;
        }
        const MoveData* m = moveData(pick_moves_[k]);
        rows.push_back({m->name,
                        std::string("Hệ ") + PokemonView::TypeName(m->type) + (m->power ? " · sức mạnh " + std::to_string(m->power) : "") +
                            " · PP " + std::to_string(m->pp),
                        "", 0, -1, false, false});
    }
    if (pg.pages > 1) rows.push_back({"Trang sau", PageNote(pg), "", 0, -1, false, false});
    view_.ShowList("Học chiêu cho ô " + std::to_string(moveset_slot_ + 1), rows, 0, 1,
                   pick_moves_.empty() ? "Chưa có chiêu nào để học lại" : "Chọn chiêu để học, thay thế chiêu trong ô");
}

// ---- Settings, the Hôm nay card, move effects --------------------------------------------------

namespace {
std::string PrefsPath() { return std::string(METALIO_SD_MOUNT) + "/.inkdesk/pokemon/settings.cfg"; }
}

PokemonApp::Prefs PokemonApp::LoadPrefs() {
    Prefs p;
    FILE* f = std::fopen(PrefsPath().c_str(), "r");
    if (!f) return p;
    char line[64];
    while (std::fgets(line, sizeof(line), f)) {
        if (std::strncmp(line, "home=", 5) == 0) p.home = line[5] == '1';
        if (std::strncmp(line, "effects=", 8) == 0) p.effects = line[8] == '1';
        if (std::strncmp(line, "box=", 4) == 0 && line[4] >= '0' && line[4] <= '2') p.box_order = line[4] - '0';
    }
    std::fclose(f);
    return p;
}

bool PokemonApp::SavePrefs(const Prefs& p) {
    const std::string dir = std::string(METALIO_SD_MOUNT) + "/.inkdesk";
    mkdir(dir.c_str(), 0775);
    mkdir((dir + "/pokemon").c_str(), 0775);
    FILE* f = std::fopen(PrefsPath().c_str(), "w");
    if (!f) return false;
    const bool ok = std::fprintf(f, "home=%d\neffects=%d\nbox=%d\n", p.home ? 1 : 0, p.effects ? 1 : 0, p.box_order) > 0;
    return std::fclose(f) == 0 && ok;
}

PokemonApp::HomeInfo PokemonApp::Home(bool sd_ok) {
    HomeInfo h;
    if (!sd_ok || !LoadPrefs().home) return h;
    PokemonSnapshot snap;
    if (Game().loadSnapshot(snap) != ServiceStatus::Ok || snap.partyCount == 0) return h;
    const PokemonRecord& r = snap.party[0];
    h.show = true;
    h.species = r.speciesId;
    h.name = r.nickname[0] ? std::string(r.nickname.data(), strnlen(r.nickname.data(), r.nickname.size()))
                           : PokemonBattle::SpeciesName(r.speciesId);
    h.level = levelForXp(r.totalXp);
    const BaseStats* bs = baseStatsFor(r.speciesId);
    const IvEvEntry ive = Game().peekIvEv(r.recordId);
    h.max_hp = bs ? battleMaxHp(bs->hp, static_cast<uint8_t>(h.level), ive.iv[0], ive.ev[0]) : 1;
    h.hp = std::min<int>(Game().peekBattleMoves(r).currentHp, h.max_hp);
    if (const PendingEvent* front = pendingEventFront(snap.state)) {
        switch (front->kind) {
        case PendingEventKind::Encounter: h.notice = "Pokémon hoang dã!"; break;
        case PendingEventKind::Trainer: h.notice = "Có người thách đấu!"; break;
        case PendingEventKind::Item: h.notice = "Có vật phẩm mới!"; break;
        case PendingEventKind::Evolution: h.notice = "Có thể tiến hóa!"; break;
        case PendingEventKind::MoveLearn: h.notice = "Có chiêu mới!"; break;
        case PendingEventKind::None: break;
        }
    }
    return h;
}

void PokemonApp::ShowSettings() {
    screen_ = Screen::Settings;
    prefs_ = LoadPrefs();
    std::vector<PokemonView::ListRow> rows = {
        {"Trên màn Hôm nay", "Thẻ bạn đồng hành thay ô Từ hôm nay", prefs_.home ? "Bật" : "Tắt", 0, -1, false, false},
        {"Hiệu ứng chiêu", "Ảnh động khi ra chiêu (chậm hơn trên e-ink)", prefs_.effects ? "Bật" : "Tắt", 0, -1, false, false},
        {"Thứ tự Hộp PC", "Chạm để đổi", prefs_.box_order == 1 ? "Số Pokédex" : prefs_.box_order == 2 ? "Tên" : "Ngày bắt", 0, -1, false, false},
        {"Xuất save ra thẻ nhớ", "Tệp pokemon-save.bin ở gốc thẻ, chép sang máy khác", "", 0, -1, false, false},
        {"Nhập save từ thẻ nhớ", "Thay save bằng tệp pokemon-save.bin", "", 0, -1, false, false},
        {"Đặt lại tiến trình", "Xóa toàn bộ, chọn lại từ đầu", "", 0, -1, false, false},
    };
    view_.ShowList("Cài đặt Pokémon", rows, 0, 1);
}

// The effect of each move of the last turn, in the order they came: frames over the target, then a blink.
void PokemonApp::PlayEffects() {
    if (!battle_ || !prefs_.effects) return;
    PokemonBattle::TurnView turn{};
    if (!battle_->TakeTurn(turn)) return;
    constexpr int kFrameMs = 120, kBlinks = 2;
    for (const bool by_player : {turn.result.playerFirst, !turn.result.playerFirst}) {
        const BattleCombatant& actor = by_player ? turn.player : turn.opponent;
        const MoveEffectStep step = moveEffectFor(actor, by_player ? turn.result.player : turn.result.opponent);
        if (step.effect == MoveEffect::None) continue;
        const bool on_opponent = by_player != step.onSelf; // the player's move lands on the opponent, unless on itself
        const uint16_t species = on_opponent ? turn.opponent.speciesId : turn.player.speciesId;
        char rel[64];
        const uint8_t frames = moveEffectFrameCount(step.effect);
        if (!pokemonMoveEffectArtPath(step.effect, 0, rel, sizeof(rel))) continue;
        if (!pokemon_art::FileExists(std::string(METALIO_SD_MOUNT) + rel)) continue; // no artwork on the card
        for (uint8_t f = 0; f < frames; ++f) {
            if (!pokemonMoveEffectArtPath(step.effect, f, rel, sizeof(rel))) break;
            view_.BattleArtFrame(on_opponent, species, std::string(METALIO_SD_MOUNT) + rel, false);
            host_.PokemonWait(kFrameMs);
        }
        if (!step.onSelf) {
            for (int i = 0; i < kBlinks; ++i) { // the target flinches
                view_.BattleArtFrame(on_opponent, species, "", true);
                host_.PokemonWait(kFrameMs);
                view_.BattleArtFrame(on_opponent, species, "", false);
                host_.PokemonWait(kFrameMs);
            }
        } else {
            view_.BattleArtFrame(on_opponent, species, "", false);
        }
    }
}
