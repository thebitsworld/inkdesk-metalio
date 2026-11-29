#include "pokemon_battle.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "PokemonDevice.h"

using namespace pokemon;

namespace {

constexpr uint8_t kBallItemFirst = static_cast<uint8_t>(EVOLUTION_ITEM_COUNT + 1U); // Poké Ball is item 7

const char* AilmentWord(Ailment a) {
    switch (a) {
    case Ailment::Paralysis: return "tê liệt";
    case Ailment::Sleep: return "ngủ say";
    case Ailment::Freeze: return "đóng băng";
    case Ailment::Burn: return "bị bỏng";
    case Ailment::Poison: return "trúng độc";
    case Ailment::Confusion: return "rối loạn";
    default: return "bất lợi";
    }
}

std::string ItemName(uint8_t id) {
    const ItemData* d = itemData(id);
    return d ? d->name : "vật phẩm";
}

} // namespace

std::string PokemonBattle::SpeciesName(uint16_t species) {
    const SpeciesData* s = speciesData(species);
    return s ? s->name : "?";
}

const char* PokemonBattle::TrainerClassName(uint8_t c) {
    static const char* const kNames[] = {"Huấn luyện viên", "Cậu bé", "Thợ bắt bọ", "Cô gái", "Người leo núi",
                                         "Vận động viên bơi", "Siêu mọt sách", "Người nuôi chim", "Nhà ngoại cảm",
                                         "Người gọi hồn", "Võ sĩ đai đen", "Ngư dân", "Người đẹp"};
    return c >= 1 && c < sizeof(kNames) / sizeof(kNames[0]) ? kNames[c] : kNames[0];
}

std::string PokemonBattle::TrainerName() const {
    if (kind_ == Kind::Trainer) return TrainerClassName(road_class_);
    if (kind_ == Kind::Gym) {
        const GymData* g = gymData(gym_index_);
        return g ? g->leaderName : "?";
    }
    return {};
}

int PokemonBattle::OpponentsLeft() const {
    if (kind_ == Kind::Wild) return 0;
    const size_t total = kind_ == Kind::Gym ? gymTeamFor(gym_index_).size() : road_team_.count;
    return static_cast<int>(total > team_progress_ ? total - team_progress_ : 0);
}

bool PokemonBattle::Refresh() { return game_.loadSnapshot(snap_) == ServiceStatus::Ok; }

bool PokemonBattle::HasHp(int slot) {
    return slot >= 0 && slot < snap_.partyCount && game_.peekBattleMoves(snap_.party[slot]).currentHp > 0;
}

int PokemonBattle::FirstUsableSlot() {
    for (int s = 0; s < snap_.partyCount; ++s) {
        if (HasHp(s)) return s;
    }
    return -1;
}

std::vector<int> PokemonBattle::SwitchTargets() {
    std::vector<int> out;
    for (int s = 0; s < snap_.partyCount; ++s) {
        if (s != slot_ && HasHp(s)) out.push_back(s);
    }
    return out;
}

int PokemonBattle::UsableCount() { return static_cast<int>(SwitchTargets().size()); }

// ---- Setting up the fighters ---------------------------------------------------------

bool PokemonBattle::SetupPlayer(int slot, bool carry) {
    if (slot < 0 || slot >= snap_.partyCount) return false;
    const PokemonRecord& fighter = snap_.party[slot];
    BattleRecordEntry entry{};
    if (game_.loadBattleEntry(fighter.recordId, entry) != ServiceStatus::Ok) return false;

    if (player_.forcedMoveId != 0 && isPartialTrapMove(player_.forcedMoveId)) opponent_.trappedTurnsRemaining = 0;
    const bool reflect = carry && player_.reflectActive, light = carry && player_.lightScreenActive,
               mist = carry && player_.mistActive;
    slot_ = slot;
    player_ = BattleCombatant{};
    player_.reflectActive = reflect;
    player_.lightScreenActive = light;
    player_.mistActive = mist;
    player_.speciesId = fighter.speciesId;
    player_.gender = fighter.gender;
    player_.isShiny = isRecordShiny(fighter);
    player_.level = levelForXp(fighter.totalXp);
    const IvEvEntry ivev = game_.ensureIvEv(fighter.recordId, player_.isShiny);
    player_.iv = ivev.iv;
    player_.ev = ivev.ev;
    const BaseStats* stats = baseStatsFor(fighter.speciesId);
    constexpr size_t hp = static_cast<size_t>(StatIndex::Hp);
    player_.maxHp = stats ? battleMaxHp(stats->hp, player_.level, player_.iv[hp], player_.ev[hp]) : 1;
    player_.currentHp = std::min<uint16_t>(entry.currentHp, player_.maxHp);
    player_.status = entry.status == Ailment::Confusion ? Ailment::None : entry.status;
    player_.statusTurns = entry.status == Ailment::Confusion ? 0 : entry.statusTurns;
    player_.toxicCounter = entry.toxicCounter;
    for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) player_.moves[i] = BattleMoveSlot{entry.moves[i], entry.pp[i]};
    player_.ppUp = entry.ppUp;
    player_.badgeBoostMask = 0;
    const uint16_t progress = snap_.state.battleProgress;
    if (progress & (1U << 0)) player_.badgeBoostMask |= BADGE_BOOST_ATTACK;
    if (progress & (1U << 2)) player_.badgeBoostMask |= BADGE_BOOST_DEFENSE;
    if (progress & (1U << 4)) player_.badgeBoostMask |= BADGE_BOOST_SPEED;
    if (progress & (1U << 6)) player_.badgeBoostMask |= BADGE_BOOST_SPECIAL;
    return true;
}

void PokemonBattle::SetupOpponent(uint16_t species, uint8_t level, const uint8_t* fixed_moves, Gender gender,
                                  bool shiny, bool carry) {
    if (opponent_.forcedMoveId != 0 && isPartialTrapMove(opponent_.forcedMoveId)) player_.trappedTurnsRemaining = 0;
    const bool reflect = carry && opponent_.reflectActive, light = carry && opponent_.lightScreenActive,
               mist = carry && opponent_.mistActive;
    opponent_ = BattleCombatant{};
    opponent_.reflectActive = reflect;
    opponent_.lightScreenActive = light;
    opponent_.mistActive = mist;
    opponent_.speciesId = species;
    opponent_.level = level;
    opponent_.gender = gender;
    opponent_.isShiny = shiny;
    if (fixed_moves) opponent_.iv.fill(15); // trainers: fixed "perfect" IVs
    else opponent_.iv = game_.rollWildIv(shiny); // wild: this roll is kept if the catch succeeds
    const BaseStats* stats = baseStatsFor(species);
    constexpr size_t hp = static_cast<size_t>(StatIndex::Hp);
    opponent_.maxHp = stats ? battleMaxHp(stats->hp, level, opponent_.iv[hp], 0) : 1;
    opponent_.currentHp = opponent_.maxHp;
    if (fixed_moves) {
        for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
            const MoveData* m = moveData(fixed_moves[i]);
            opponent_.moves[i] = BattleMoveSlot{fixed_moves[i], m ? m->pp : uint8_t{0}};
        }
        game_.markSpeciesSeen(species); // met in a trainer's team: seen
        return;
    }
    std::array<uint8_t, BATTLE_MOVE_SLOTS> ids{}, pp{};
    defaultMovesetForLevel(species, level, ids, pp);
    for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) opponent_.moves[i] = BattleMoveSlot{ids[i], pp[i]};
}

GymTeamMember PokemonBattle::TeamMember(size_t position) const {
    const size_t member = order_[position];
    if (kind_ == Kind::Trainer) return road_team_.members[member];
    const auto team = gymTeamFor(gym_index_);
    GymTeamMember m = team[member];
    if (gym_index_ == CHAMPION_GYM_INDEX && member == team.size() - 1) { // by member: a Whirlwind may reorder the team
        uint16_t starter = snap_.state.starterSpeciesId;
        if (starter != 0) m = championFinalSlotFor(starter); // the rival picks what beats your starter
    }
    return m;
}

void PokemonBattle::SetupTeamOpponent(size_t position, bool carry) {
    const GymTeamMember m = TeamMember(position);
    SetupOpponent(m.speciesId, m.level, m.moves.data(), game_.rollGenderFor(m.speciesId), false, carry);
    // Gyms 1-3 and road trainers make the most mistakes, gyms 4-8 fewer, the Elite Four and the Champion almost none.
    opponent_.aiSkill = kind_ == Kind::Trainer || gym_index_ <= 3 ? 1 : gym_index_ <= 8 ? 2 : 3;
    Bench& b = bench_[order_[position]];
    if (b.saved) { // this member was sent back earlier: it returns as it left
        opponent_.currentHp = std::min(b.hp, opponent_.maxHp);
        opponent_.status = b.status;
        opponent_.statusTurns = b.turns;
        for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) opponent_.moves[i].currentPp = b.pp[i];
        b = {};
    }
}

namespace {

uint16_t Worst(PokemonType attack, const SpeciesData& defender) {
    return typeEffectivenessPercent(attack, defender.primaryType, defender.secondaryType);
}

// How hard the player's moves can hit `defender` (100 = normal); moves without power do not count.
uint16_t Threat(const BattleCombatant& player, const SpeciesData& player_species, const SpeciesData& defender) {
    uint16_t worst = 0;
    bool any = false;
    for (uint8_t slot = 0; slot < BATTLE_MOVE_SLOTS; ++slot) {
        const BattleMoveSlot& move = player.moves[slot];
        if (move.moveId == 0 || move.currentPp == 0) continue;
        const MoveData* d = moveData(move.moveId);
        if (!d || d->power == 0) continue;
        any = true;
        worst = std::max(worst, Worst(d->type, defender));
    }
    if (any) return worst;
    uint16_t w = Worst(player_species.primaryType, defender);
    if (player_species.secondaryType != PokemonType::None) w = std::max(w, Worst(player_species.secondaryType, defender));
    return w;
}

} // namespace

// The trainer may heal or swap its Pokémon instead of attacking (the game's AI): true when it did, with the line.
bool PokemonBattle::TrainerAct(std::string& line) {
    if (kind_ == Kind::Wild || opponent_.currentHp == 0) return false;
    if (opponent_.trappedTurnsRemaining > 0 || opponent_.forcedMoveId != 0 || opponent_.bideTurnsRemaining > 0 ||
        opponent_.mustRecharge) {
        return false;
    }
    const std::string name = TrainerName();
    const uint32_t hp_percent = opponent_.maxHp == 0 ? 100U : static_cast<uint32_t>(opponent_.currentHp) * 100U / opponent_.maxHp;
    const uint16_t threat = bestExpectedDamage(player_, opponent_);
    const bool knockout_range = hp_percent <= 50U && threat >= opponent_.currentHp;
    const bool heal_wasted = threat >= opponent_.maxHp;
    if (heal_charges_ > 0 && opponent_.maxHp > 0 && (hp_percent <= 25U || knockout_range) && !heal_wasted) {
        opponent_.currentHp = opponent_.maxHp;
        opponent_.status = Ailment::None;
        opponent_.statusTurns = 0;
        opponent_.toxicCounter = 0;
        --heal_charges_;
        line = name + " dùng thuốc hồi phục cho " + SpeciesName(opponent_.speciesId) + "!";
        return true;
    }
    if (kind_ == Kind::Gym && gym_index_ == CHAMPION_GYM_INDEX) return false;
    const size_t total = kind_ == Kind::Gym ? gymTeamFor(gym_index_).size() : road_team_.count;
    if (team_progress_ + 1 >= total) return false;
    const SpeciesData* player_species = speciesData(player_.speciesId);
    const SpeciesData* current = speciesData(opponent_.speciesId);
    if (!player_species || !current) return false;
    const uint16_t danger = Threat(player_, *player_species, *current);
    if (danger < 200 || opponent_.maxHp == 0 || static_cast<uint32_t>(opponent_.currentHp) * 100U / opponent_.maxHp > 50U) {
        return false;
    }
    for (size_t candidate = team_progress_ + 1; candidate < total; ++candidate) {
        const SpeciesData* cand = speciesData(TeamMember(candidate).speciesId);
        if (!cand || Threat(player_, *player_species, *cand) > 100U) continue;
        SendOutInstead(candidate);
        line = name + " cho " + SpeciesName(opponent_.speciesId) + " ra sân.";
        return true;
    }
    return false;
}

// The trainer's Pokémon out now goes back (keeping its HP, status and PP) and the one at `position` comes out.
void PokemonBattle::SendOutInstead(size_t position) {
    Bench& b = bench_[order_[team_progress_]];
    b.saved = true;
    b.hp = opponent_.currentHp;
    const bool confused = opponent_.status == Ailment::Confusion;
    b.status = confused ? Ailment::None : opponent_.status;
    b.turns = confused ? 0 : opponent_.statusTurns;
    for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) b.pp[i] = opponent_.moves[i].currentPp;
    std::swap(order_[team_progress_], order_[position]);
    SetupTeamOpponent(team_progress_, true);
}

// Teleport only means something in the wild (an escape); against a trainer it fails, on either side. So does a
// trainer battle's Roar/Whirlwind when the side it hits has nobody left to send out instead.
void PokemonBattle::SettleForBattleKind(BattleTurnResult& r) {
    if (kind_ == Kind::Wild) return;
    if (r.player.event == BattleLogEvent::Teleported) r.player.event = BattleLogEvent::MoveFailed;
    if (r.opponent.event == BattleLogEvent::Teleported) r.opponent.event = BattleLogEvent::MoveFailed;
    if (r.player.event == BattleLogEvent::ForcedSwitch && OpponentsLeft() <= 1) r.player.event = BattleLogEvent::MoveFailed;
    if (r.opponent.event == BattleLogEvent::ForcedSwitch && UsableCount() == 0) r.opponent.event = BattleLogEvent::MoveFailed;
}

bool PokemonBattle::StartWild(const PendingEvent& ev) {
    kind_ = Kind::Wild;
    caught_ = 0;
    end_ = End::None;
    must_switch_ = false;
    run_attempts_ = 0;
    if (!Refresh()) return Fail();
    const int slot = FirstUsableSlot();
    if (slot < 0) return false; // nobody can fight: end() stays None
    if (!SetupPlayer(slot, false)) return Fail();
    SetupOpponent(ev.speciesId, ev.level, nullptr, ev.gender, ev.isShiny, false);
    log_ = "Một " + SpeciesName(opponent_.speciesId) + " hoang dã xuất hiện!\nTiến lên, " + SpeciesName(player_.speciesId) + "!";
    return true;
}

bool PokemonBattle::StartTrainer(const PendingEvent& ev) {
    kind_ = Kind::Trainer;
    end_ = End::None;
    must_switch_ = false;
    if (!Refresh()) return Fail();
    TrainerTeam team;
    if (!buildTrainerTeam(ev.speciesId, ev.level, ev.recordId, team) || team.count == 0) return Fail();
    const int slot = FirstUsableSlot();
    if (slot < 0) return false; // nobody can fight: end() stays None
    if (!SetupPlayer(slot, false)) return Fail();
    road_team_ = team;
    road_class_ = static_cast<uint8_t>(ev.speciesId);
    team_progress_ = 0;
    for (size_t i = 0; i < order_.size(); ++i) order_[i] = i;
    bench_ = {};
    heal_charges_ = 0;
    SetupTeamOpponent(0, false);
    log_ = TrainerName() + " muốn đấu với bạn!\n" + TrainerName() + " cho " + SpeciesName(opponent_.speciesId) +
           " ra sân.\nTiến lên, " + SpeciesName(player_.speciesId) + "!";
    return true;
}

bool PokemonBattle::StartGym(uint8_t gym_index) {
    kind_ = Kind::Gym;
    end_ = End::None;
    must_switch_ = false;
    if (!Refresh() || gymTeamFor(gym_index).empty()) return Fail();
    const int slot = FirstUsableSlot();
    if (slot < 0) return false; // nobody can fight: end() stays None
    if (!SetupPlayer(slot, false)) return Fail();
    gym_index_ = gym_index;
    team_progress_ = 0;
    for (size_t i = 0; i < order_.size(); ++i) order_[i] = i;
    bench_ = {};
    heal_charges_ = 2;
    SetupTeamOpponent(0, false);
    log_ = TrainerName() + " cho " + SpeciesName(opponent_.speciesId) + " ra sân.\nTiến lên, " +
           SpeciesName(player_.speciesId) + "!";
    return true;
}

// ---- Turns ------------------------------------------------------------------------------

void PokemonBattle::SavePlayer() {
    if (slot_ < 0 || slot_ >= snap_.partyCount) return;
    BattleRecordEntry e{};
    e.recordId = snap_.party[slot_].recordId;
    if (player_.transformed) {
        const BattleRecordEntry old = game_.peekBattleMoves(snap_.party[slot_]);
        e.moves = old.moves;
        e.pp = old.pp;
        e.ppUp = old.ppUp;
    } else {
        for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
            if (player_.mimicActive && player_.mimicSlot == i) {
                e.moves[i] = MIMIC_MOVE_ID;
                e.pp[i] = player_.mimicOriginalPp;
            } else {
                e.moves[i] = player_.moves[i].moveId;
                e.pp[i] = player_.moves[i].currentPp;
            }
            e.ppUp[i] = player_.ppUp[i];
        }
    }
    e.currentHp = player_.currentHp;
    e.status = player_.status;
    e.statusTurns = player_.statusTurns;
    e.toxicCounter = player_.status == Ailment::Poison ? player_.toxicCounter : 0;
    game_.saveBattleEntry(e);
}

std::string PokemonBattle::Action(const BattleCombatant& a, const BattleCombatant& d, const BattleActionResult& r) const {
    if (!r.acted) return {};
    const std::string an = SpeciesName(a.speciesId), dn = SpeciesName(d.speciesId);
    // A slot past the four is Struggle.
    uint8_t move_id = r.redirectedMoveId ? r.redirectedMoveId
                                         : (r.moveSlot < BATTLE_MOVE_SLOTS ? a.moves[r.moveSlot].moveId : STRUGGLE_MOVE_ID);
    const MoveData* move = moveData(move_id);
    const std::string mn = move ? move->name : "đòn đánh";
    std::string s;
    switch (r.event) {
    case BattleLogEvent::MoveMissed: s = an + " dùng " + mn + ". Trượt!"; break;
    case BattleLogEvent::MoveNoEffect: s = an + " dùng " + mn + ". Không có tác dụng."; break;
    case BattleLogEvent::MoveHit: s = an + " dùng " + mn + "!"; break;
    case BattleLogEvent::MoveSuperEffective: s = an + " dùng " + mn + ". Rất hiệu quả!"; break;
    case BattleLogEvent::MoveNotVeryEffective: s = an + " dùng " + mn + ". Không hiệu quả lắm."; break;
    case BattleLogEvent::MoveHadNoPp: s = an + " hết PP cho " + mn + "!"; break;
    case BattleLogEvent::StatusPreventedMove: s = an + " không thể ra đòn!"; break;
    case BattleLogEvent::ConfusionSelfHit: s = an + " rối loạn và tự đánh mình!"; break;
    case BattleLogEvent::InflictedStatus: s = an + " dùng " + mn + ". " + dn + " " + AilmentWord(d.status) + "!"; break;
    case BattleLogEvent::StatusCured: s = an + " đã hồi phục khỏi trạng thái bất lợi."; break;
    case BattleLogEvent::StatusDamage: s = an + " chịu sát thương do trạng thái."; break;
    case BattleLogEvent::Fainted: s = an + " đã gục!"; break;
    case BattleLogEvent::StatRaised: s = an + " dùng " + mn + ". Chỉ số tăng!"; break;
    case BattleLogEvent::StatLowered: s = an + " dùng " + mn + ". Chỉ số của " + dn + " giảm!"; break;
    case BattleLogEvent::StatChangeFailed: s = an + " dùng " + mn + ". Không thay đổi thêm được."; break;
    case BattleLogEvent::StatsReset: s = "Mọi thay đổi chỉ số được xóa sạch."; break;
    case BattleLogEvent::OneHitKo: s = an + " dùng " + mn + ". Hạ gục chỉ bằng một đòn!"; break;
    case BattleLogEvent::MoveFailed: s = an + " dùng " + mn + ". Nhưng thất bại!"; break;
    case BattleLogEvent::Flinched: s = an + " bị choáng, không thể ra đòn!"; break;
    case BattleLogEvent::ChargingMove: s = an + " đang dồn sức..."; break;
    case BattleLogEvent::Seeded: s = an + " dùng " + mn + ". " + dn + " bị hạt hút máu!"; break;
    case BattleLogEvent::BuffApplied: s = an + " dùng " + mn + ". Lá chắn dựng lên!"; break;
    case BattleLogEvent::ForcedSwitch: s = an + " dùng " + mn + ". " + dn + " bị đẩy lui!"; break;
    case BattleLogEvent::MoveDisabled: s = an + " dùng " + mn + ". Một chiêu của " + dn + " bị khóa!"; break;
    case BattleLogEvent::SubstituteUp: s = an + " tạo ra một thế thân!"; break;
    case BattleLogEvent::Transformed: s = an + " biến hình thành " + dn + "!"; break;
    case BattleLogEvent::MimicCopied: s = an + " sao chép một chiêu!"; break;
    case BattleLogEvent::ConversionApplied: s = an + " đổi hệ giống " + dn + "!"; break;
    case BattleLogEvent::MustRecharge: s = an + " phải nghỉ lấy sức!"; break;
    case BattleLogEvent::Trapped: s = an + " bị giữ chặt, không thể ra đòn!"; break;
    case BattleLogEvent::NothingHappened: s = an + " dùng " + mn + ". Nhưng không có gì xảy ra."; break;
    case BattleLogEvent::Teleported: s = an + " dịch chuyển đi mất!"; break;
    case BattleLogEvent::None: break;
    }
    if (r.critical) s += " Đòn chí mạng!";
    if (r.hitCount > 1) s += " Trúng " + std::to_string(r.hitCount) + " lần!";
    if (r.recoilApplied) s += " " + an + " bị phản lực.";
    if (r.drainApplied) s += " " + an + " hút lại sinh lực.";
    if (r.statDropApplied) s += " Chỉ số của " + dn + " giảm.";
    return s;
}

std::string PokemonBattle::Turn(const BattleTurnResult& r) const {
    const std::string p = Action(player_, opponent_, r.player), o = Action(opponent_, player_, r.opponent);
    return p.empty() ? o : (o.empty() ? p : p + "\n" + o);
}

bool PokemonBattle::MoveUsable(int slot) const {
    if (slot < 0 || slot >= static_cast<int>(BATTLE_MOVE_SLOTS)) return false;
    const BattleMoveSlot& m = player_.moves[slot];
    if (m.moveId == 0 || m.currentPp == 0) return false;
    return !(player_.disableTurnsRemaining > 0 && player_.disabledMoveSlot == slot);
}

int PokemonBattle::ForcedSlot() {
    if (player_.mustRecharge) return BATTLE_MOVE_SLOTS; // the turn is spent recharging
    // Mid-charge (Fly, Dig...), mid-trap (Wrap...), or bracing for Bide: the same move again.
    const uint8_t continuing = player_.bideTurnsRemaining > 0 ? BIDE_MOVE_ID : player_.forcedMoveId;
    if (continuing != 0) {
        for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
            if (player_.moves[i].moveId == continuing) return static_cast<int>(i);
        }
        // Not among its moves (should not happen): drop the forced state rather than lock the battle.
        if (isPartialTrapMove(player_.forcedMoveId)) opponent_.trappedTurnsRemaining = 0; // and let go of the target
        player_.forcedMoveId = 0;
        player_.forcedTurnsRemaining = 0;
        player_.invulnerable = false;
        player_.bideTurnsRemaining = 0;
    }
    for (int i = 0; i < static_cast<int>(BATTLE_MOVE_SLOTS); ++i) {
        if (MoveUsable(i)) return -1;
    }
    return BATTLE_MOVE_SLOTS; // nothing usable: Struggle
}

void PokemonBattle::Fight(int slot) {
    if (end_ != End::None || must_switch_) return;
    std::string trainer_line;
    if (TrainerAct(trainer_line)) { // the trainer heals or swaps instead of attacking: only the player's move resolves
        BattleTurnResult r = game_.resolvePlayerOnlyTurn(player_, opponent_, static_cast<uint8_t>(slot));
        SettleForBattleKind(r);
        SavePlayer();
        last_turn_ = {r, player_, opponent_};
        has_turn_ = true;
        const std::string p = Action(player_, opponent_, r.player);
        log_ = trainer_line + (p.empty() ? "" : "\n" + p);
        AfterTurn(r);
        return;
    }
    // A Pokémon blown away by Roar/Whirlwind before it acts loses its move: the engine needs to know whether
    // each side has anyone to send out instead (in the wild, Roar ends the battle on either side).
    const bool wild = kind_ == Kind::Wild;
    BattleTurnResult r = game_.resolveBattleTurn(player_, opponent_, static_cast<uint8_t>(slot), wild,
                                                 !wild && UsableCount() > 0, !wild && OpponentsLeft() > 1);
    SettleForBattleKind(r);
    SavePlayer();
    last_turn_ = {r, player_, opponent_};
    has_turn_ = true;
    log_ = Turn(r);
    AfterTurn(r);
}

void PokemonBattle::AfterTurn(const BattleTurnResult& r) {
    if (r.opponent.event == BattleLogEvent::Teleported) { // only in the wild (SettleForBattleKind): it flees
        // Ahead of the outcome: whatever else the turn says, a Pokémon that has already left is not fought on (the
        // engine skips the end-of-turn tick after it, in a turn of its own too - stepOpponentOnlyTurn's wildEncounter).
        uint32_t c = 0;
        game_.resolveEncounter(EncounterChoice::Pass, c);
        Refresh();
        Finish(End::Passed, SpeciesName(opponent_.speciesId) + " đã dịch chuyển đi mất.");
    } else if (kind_ == Kind::Wild && r.opponent.event == BattleLogEvent::ForcedSwitch) {
        // Gen 1: a wild Pokémon's Roar/Whirlwind blows the player out of the battle (no forced switch, as a
        // trainer's does) - the same early check as Teleport just above, for the same reason.
        uint32_t c = 0;
        game_.resolveEncounter(EncounterChoice::Pass, c);
        Refresh();
        Finish(End::Passed, SpeciesName(player_.speciesId) + " bị thổi bay khỏi trận đấu.");
    } else if (r.outcome == BattleOutcome::PlayerWon) {
        OpponentDown();
    } else if (r.outcome == BattleOutcome::OpponentWon) {
        PlayerDown();
    } else if (r.opponent.event == BattleLogEvent::ForcedSwitch && UsableCount() > 0) {
        must_switch_ = true;
    } else if (r.player.event == BattleLogEvent::ForcedSwitch || r.player.event == BattleLogEvent::Teleported) {
        if (kind_ == Kind::Wild) {
            uint32_t c = 0;
            game_.resolveEncounter(EncounterChoice::Pass, c);
            Refresh();
            Finish(End::Passed, "Bạn đã rời khỏi trận đấu.");
        } else if (r.player.event == BattleLogEvent::ForcedSwitch && OpponentsLeft() > 1) {
            // Blown back to the trainer, not beaten: it waits behind the next one, as it was.
            SendOutInstead(team_progress_ + 1);
            log_ += (log_.empty() ? "" : "\n") + TrainerName() + " cho " + SpeciesName(opponent_.speciesId) + " ra sân.";
        }
    }
}

// The opponent's action can blow the player's Pokémon away or teleport a wild one too: the same handling as a turn.
void PokemonBattle::AfterOpponentOnlyTurn(const BattleTurnResult& r) { AfterTurn(r); }

void PokemonBattle::SyncPlayerAfterXp() {
    if (slot_ < 0 || !Refresh() || slot_ >= snap_.partyCount) return;
    const PokemonRecord& f = snap_.party[slot_];
    const IvEvEntry ivev = game_.ensureIvEv(f.recordId, player_.isShiny);
    player_.ev = ivev.ev;
    const uint8_t level = levelForXp(f.totalXp);
    if (const BaseStats* stats = baseStatsFor(f.speciesId)) {
        constexpr size_t hp = static_cast<size_t>(StatIndex::Hp);
        const uint16_t max_hp = battleMaxHp(stats->hp, level, player_.iv[hp], player_.ev[hp]);
        if (player_.currentHp > 0 && max_hp > player_.maxHp) {
            player_.currentHp = static_cast<uint16_t>(std::min<int>(max_hp, player_.currentHp + (max_hp - player_.maxHp)));
        }
        player_.maxHp = max_hp;
    }
    player_.level = level;
    if (!player_.transformed) { // a move learned by the level-up takes an empty slot
        const BattleRecordEntry stored = game_.peekBattleMoves(f);
        for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
            if (player_.moves[i].moveId == 0 && stored.moves[i] != 0) {
                player_.moves[i] = BattleMoveSlot{stored.moves[i], stored.pp[i]};
                player_.ppUp[i] = stored.ppUp[i];
            }
        }
    }
}

void PokemonBattle::OpponentDown() {
    const std::string foe = SpeciesName(opponent_.speciesId);
    // Gen 1 pays no XP (or stat experience) to a Pokémon that fainted itself: a mutual KO (its Explosion, a
    // shared poison tick) wins the fight but leaves the fighter empty-handed.
    const bool fighter = slot_ >= 0 && slot_ < snap_.partyCount && player_.currentHp > 0;
    if (kind_ == Kind::Wild) {
        // The encounter is closed before the XP is paid: one that could not be closed stays to be fought again,
        // and must not pay twice.
        uint32_t c = 0;
        if (game_.resolveEncounter(EncounterChoice::Pass, c) != ServiceStatus::Ok) {
            Finish(End::Error, "Không lưu được kết quả. Kiểm tra thẻ nhớ.");
            return;
        }
        if (fighter) game_.awardBattleXp(snap_.party[slot_].recordId, opponent_.level, false, opponent_.realSpeciesId());
        const bool both = player_.currentHp == 0;
        Refresh();
        Finish(End::Won, foe + " đã gục!" + (both ? "\n" + SpeciesName(player_.speciesId) + " của bạn cũng đã gục!" : ""));
        return;
    }
    if (fighter) {
        game_.awardBattleXp(snap_.party[slot_].recordId, opponent_.level, kind_ == Kind::Trainer, opponent_.realSpeciesId());
        SyncPlayerAfterXp();
    }
    const bool both = player_.currentHp == 0;
    AdvanceOrFinish(both);
}

void PokemonBattle::PlayerDown() {
    if (UsableCount() > 0) {
        // Both fell (its Explosion, a shared poison tick): the opponent is down too, not left standing at 0 HP
        // to be caught or fought on.
        if (opponent_.currentHp == 0) {
            OpponentDown();
            return;
        }
        must_switch_ = true;
        log_ += (log_.empty() ? "" : "\n") + SpeciesName(player_.speciesId) + " của bạn đã gục! Hãy chọn Pokémon khác.";
        return;
    }
    LoseWildOrTrainer();
}

void PokemonBattle::LoseWildOrTrainer() {
    if (kind_ == Kind::Gym) {
        FinishGym(false, false);
    } else if (kind_ == Kind::Trainer) {
        FinishTrainer(false, false);
    } else {
        uint32_t c = 0;
        game_.resolveEncounter(EncounterChoice::Pass, c);
        Refresh();
        Finish(End::Lost, SpeciesName(player_.speciesId) + " của bạn đã gục! Bạn không còn Pokémon nào đủ sức.");
    }
}

void PokemonBattle::AdvanceOrFinish(bool both) {
    ++team_progress_;
    const size_t total = kind_ == Kind::Gym ? gymTeamFor(gym_index_).size() : road_team_.count;
    if (team_progress_ < total) {
        SetupTeamOpponent(team_progress_, true);
        log_ += (log_.empty() ? "" : "\n") + TrainerName() + " cho " + SpeciesName(opponent_.speciesId) + " ra sân.";
        if (both) {
            if (UsableCount() > 0) must_switch_ = true;
            else LoseWildOrTrainer();
        }
        return;
    }
    if (kind_ == Kind::Gym) FinishGym(true, both);
    else FinishTrainer(true, both);
}

void PokemonBattle::FinishTrainer(bool won, bool both) {
    // The trainer is resolved before the XP is paid: one that could not be resolved stays to be fought again,
    // and must not pay twice.
    uint8_t reward = 0;
    if (game_.resolveTrainer(won, reward) != ServiceStatus::Ok) {
        Finish(End::Error, "Không lưu được kết quả. Kiểm tra thẻ nhớ.");
        return;
    }
    if (won && slot_ >= 0 && slot_ < snap_.partyCount && player_.currentHp > 0) { // none for a fainted fighter
        game_.awardFixedXp(snap_.party[slot_].recordId, ROAD_TRAINER_VICTORY_XP);
    }
    Refresh();
    std::string text = won ? "Bạn đã đánh bại " + TrainerName() + "!" : "Bạn đã thua. Hãy luyện thêm rồi thử lại.";
    if (won && both) text += "\n" + SpeciesName(player_.speciesId) + " của bạn cũng đã gục!";
    if (reward != 0) text += "\n" + TrainerName() + " để lại " + ItemName(reward) + ".";
    Finish(won ? End::Won : End::Lost, text);
}

void PokemonBattle::FinishGym(bool won, bool both) {
    if (!won) {
        Refresh();
        Finish(End::Lost, "Bạn đã thua " + TrainerName() + ". Hãy luyện thêm rồi thử lại.");
        return;
    }
    if (game_.markGymDefeated(gym_index_) != ServiceStatus::Ok) {
        Finish(End::Error, "Không lưu được kết quả. Kiểm tra thẻ nhớ.");
        return;
    }
    const GymData* g = gymData(gym_index_);
    std::string text = "Bạn đã đánh bại " + TrainerName() + "!";
    if (g && g->badgeName[0]) text += " Nhận được huy hiệu " + std::string(g->badgeName) + ".";
    if (both) text += "\n" + SpeciesName(player_.speciesId) + " của bạn cũng đã gục!";
    Refresh();
    if (gym_index_ == CHAMPION_GYM_INDEX && game_.captureHallOfFame() == ServiceStatus::Ok) {
        text += "\nBạn đã trở thành Nhà vô địch! Đội hình đã được ghi vào Đại sảnh Danh vọng.";
    }
    Finish(End::Won, text);
}

void PokemonBattle::Finish(End end, const std::string& text) {
    end_ = end;
    result_ = text;
    must_switch_ = false;
}

// ---- The other actions ------------------------------------------------------------------

namespace {
// What an action that is not a move does to the turn: the opponent acts alone.
}

void PokemonBattle::Throw(BallKind ball) {
    if (end_ != End::None || kind_ != Kind::Wild || must_switch_ || Locked()) return;
    const size_t index = static_cast<size_t>(ball);
    if (index >= 4 || snap_.state.bagCounts[index] == 0) return;
    const bool caught = game_.attemptBattleCatch(opponent_, ball);
    if (game_.consumeBagItem(static_cast<uint8_t>(kBallItemFirst + index)) != ServiceStatus::Ok) {
        Finish(End::Error, "Không lưu được. Kiểm tra thẻ nhớ.");
        return;
    }
    SavePlayer();
    Refresh();
    if (!caught) {
        BattleTurnResult r = game_.resolveOpponentOnlyTurn(player_, opponent_, kind_ == Kind::Wild);
        SettleForBattleKind(r);
        SavePlayer();
        const std::string o = Action(opponent_, player_, r.opponent);
        log_ = SpeciesName(opponent_.speciesId) + " đã thoát ra khỏi bóng!" + (o.empty() ? "" : "\n" + o);
        AfterOpponentOnlyTurn(r);
        return;
    }
    const uint32_t fighter = slot_ >= 0 && slot_ < snap_.partyCount ? snap_.party[slot_].recordId : 0;
    const uint16_t species = opponent_.realSpeciesId();
    uint32_t record = 0;
    const ServiceStatus st = game_.resolveEncounter(EncounterChoice::Catch, record, &opponent_.iv);
    // XP only once the catch is saved: an encounter left in the queue (box full, a write error) must not pay twice.
    if (st == ServiceStatus::Ok && record != 0 && fighter != 0) {
        game_.awardBattleXp(fighter, opponent_.level, false, species);
    }
    Refresh();
    if (st == ServiceStatus::BoxFull) {
        Finish(End::BoxFull, "Hộp PC và đội hình đều đã đầy. Hãy thả bớt Pokémon rồi thử lại.");
    } else if (st != ServiceStatus::Ok || record == 0) {
        Finish(End::Error, "Không lưu được. Kiểm tra thẻ nhớ.");
    } else {
        caught_ = record;
        Finish(End::Caught, "Đã bắt được " + SpeciesName(species) + "!");
    }
}

void PokemonBattle::Forfeit() {
    if (end_ != End::None || kind_ == Kind::Wild || must_switch_ || Locked()) return;
    SavePlayer();
    if (kind_ == Kind::Trainer) { // the trainer leaves: a loss, nothing gained or lost
        FinishTrainer(false, false);
        if (end_ == End::Lost) result_ = "Bạn đã bỏ cuộc. " + TrainerName() + " rời đi.";
        return;
    }
    Refresh();
    Finish(End::Passed, "Bạn đã bỏ cuộc. Có thể thách đấu " + TrainerName() + " lại bất cứ lúc nào.");
}

void PokemonBattle::Run() {
    if (end_ != End::None || kind_ != Kind::Wild || must_switch_ || Locked()) return;
    const bool escaped = game_.attemptRunFromBattle(player_, opponent_, run_attempts_);
    if (run_attempts_ < 255) ++run_attempts_;
    if (escaped) {
        uint32_t c = 0;
        game_.resolveEncounter(EncounterChoice::Pass, c);
        SavePlayer();
        Refresh();
        Finish(End::Ran, "Bạn đã chạy thoát an toàn.");
        return;
    }
    BattleTurnResult r = game_.resolveOpponentOnlyTurn(player_, opponent_, kind_ == Kind::Wild);
    SettleForBattleKind(r);
    SavePlayer();
    const std::string o = Action(opponent_, player_, r.opponent);
    log_ = "Không chạy thoát được!" + (o.empty() ? "" : "\n" + o);
    AfterOpponentOnlyTurn(r);
}

bool PokemonBattle::Switch(int slot) {
    if (end_ != End::None || slot == slot_ || !HasHp(slot)) return false;
    const bool forced = must_switch_;
    if (!forced && Locked()) return false;
    SavePlayer();
    if (!SetupPlayer(slot, true)) {
        Finish(End::Error, "Không lưu được. Kiểm tra thẻ nhớ.");
        return false;
    }
    must_switch_ = false;
    const std::string go = "Tiến lên, " + SpeciesName(player_.speciesId) + "!";
    if (forced) {
        log_ = go;
        return true;
    }
    BattleTurnResult r = game_.resolveOpponentOnlyTurn(player_, opponent_, kind_ == Kind::Wild);
    SettleForBattleKind(r);
    SavePlayer();
    const std::string o = Action(opponent_, player_, r.opponent);
    log_ = go + (o.empty() ? "" : "\n" + o);
    AfterOpponentOnlyTurn(r);
    return true;
}

// The player used its turn on something else (an item): the opponent acts alone.
void PokemonBattle::OpponentTurnAfter(const std::string& line) {
    BattleTurnResult r = game_.resolveOpponentOnlyTurn(player_, opponent_, kind_ == Kind::Wild);
    SettleForBattleKind(r);
    SavePlayer();
    const std::string o = Action(opponent_, player_, r.opponent);
    log_ = line + (o.empty() ? "" : "\n" + o);
    AfterOpponentOnlyTurn(r);
}

bool PokemonBattle::UseMedicine(uint8_t item_id, int target, int move_slot) {
    if (end_ != End::None || must_switch_ || Locked() || slot_ < 0 || target < 0 || target >= snap_.partyCount) return false;
    SavePlayer();
    const bool active = target == slot_;
    const PokemonRecord who = snap_.party[target];
    // `active`: a confusion on the fighter is live and may be cured; anywhere else it is stale.
    if (game_.useConsumableAndConsumeItem(who.recordId, item_id, ConsumableUse{move_slot, active}) != UseConsumableOutcome::Applied) {
        return false;
    }
    Refresh();
    if (active) { // what the item changed on the fighter
        const BattleRecordEntry e = game_.peekBattleMoves(who);
        player_.currentHp = std::min<uint16_t>(e.currentHp, player_.maxHp);
        player_.status = e.status;
        player_.statusTurns = e.statusTurns;
        player_.toxicCounter = e.toxicCounter;
        for (size_t i = 0; i < BATTLE_MOVE_SLOTS; ++i) {
            if (player_.moves[i].moveId == e.moves[i]) player_.moves[i].currentPp = e.pp[i];
        }
    }
    const std::string name = who.nickname[0] ? std::string(who.nickname.data(), strnlen(who.nickname.data(), who.nickname.size()))
                                             : SpeciesName(who.speciesId);
    OpponentTurnAfter("Đã dùng " + ItemName(item_id) + " cho " + name + ".");
    return true;
}

bool PokemonBattle::UseBoost(uint8_t item_id) {
    if (end_ != End::None || must_switch_ || Locked() || !battleBoostItemWouldApply(player_, item_id)) return false;
    if (game_.consumeBagItem(item_id) != ServiceStatus::Ok) return false;
    applyBattleBoostItem(player_, item_id);
    Refresh();
    OpponentTurnAfter(SpeciesName(player_.speciesId) + " dùng " + ItemName(item_id) + "!");
    return true;
}
