#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace zdd {

constexpr int LANES = 5;
constexpr int COLS = 9;
constexpr double GRID_X = 145.0;
constexpr double GRID_Y = 136.0;
constexpr double CELL_W = 96.0;
constexpr double CELL_H = 98.0;

enum class HeroKind {
    Miner = 0,
    Turret = 1,
    Firewall = 2,
    Cryo = 3,
    Emp = 4
};

enum class MalwareKind {
    Worm,
    Trojan,
    Ransomware,
    Spyware,
    Ddos,
    Boss
};

enum class ProjectileKind {
    Bolt,
    Cryo,
    Emp
};

enum class GameStatus {
    Playing,
    Victory,
    GameOver
};

struct HeroSpec {
    HeroKind kind;
    const char* id;
    int cost;
    double recharge;
    int hp;
    double cooldown;
};

constexpr HeroSpec HERO_SPECS[5] = {
    {HeroKind::Miner,    "miner",    50,  4.0, 90,  6.5},
    {HeroKind::Turret,   "turret",   100, 4.5, 110, 1.3},
    {HeroKind::Firewall, "firewall", 75,  8.0, 480, 999.0},
    {HeroKind::Cryo,     "cryo",     125, 6.0, 110, 1.5},
    {HeroKind::Emp,      "emp",      175, 8.5, 130, 2.3}
};

struct SpawnEvent {
    double time;
    int lane;
    MalwareKind kind;
    bool spawned = false;
};

struct WavePlan {
    int number;
    const char* name;
    double hpScale;
    double duration;
    std::vector<SpawnEvent> events;
};

struct BandwidthOrb {
    int id;
    double x;
    double y;
    double targetY;
    int value;
    double life;
    bool collected = false;
    double collectAnim = 0.0;
};

struct LaneSweeper {
    int lane;
    double x;
    bool active = true;
    bool triggered = false;
};

struct ParticleEvent {
    double x;
    double y;
    const char* kind;
    int count;
};

class GameEngine;

class Entity {
protected:
    int lane_;
    double x_;
    double y_;
    int hp_;
    int maxHp_;
    double hitFlash_ = 0.0;

public:
    Entity(int lane, double x, double y, int hp)
        : lane_(lane), x_(x), y_(y), hp_(hp), maxHp_(hp) {}
    virtual ~Entity() = default;

    bool isAlive() const { return hp_ > 0; }
    int lane() const { return lane_; }
    double x() const { return x_; }
    double y() const { return y_; }
    int hp() const { return hp_; }
    int maxHp() const { return maxHp_; }
    double hitFlash() const { return hitFlash_; }

    virtual void takeDamage(int dmg) {
        hp_ = std::max(0, hp_ - dmg);
        hitFlash_ = 0.12;
    }

    virtual void update(double dt) {
        if (hitFlash_ > 0.0) hitFlash_ = std::max(0.0, hitFlash_ - dt);
    }
};

class Hero : public Entity {
private:
    HeroKind kind_;
    int col_;
    double cooldown_;
    double timer_;
    double anim_ = 0.0;

public:
    Hero(HeroKind kind, int lane, int col)
        : Entity(lane,
                 GRID_X + col * CELL_W + CELL_W * 0.5,
                 GRID_Y + lane * CELL_H + CELL_H * 0.5,
                 HERO_SPECS[static_cast<int>(kind)].hp),
          kind_(kind),
          col_(col),
          cooldown_(HERO_SPECS[static_cast<int>(kind)].cooldown),
          timer_(HERO_SPECS[static_cast<int>(kind)].cooldown * 0.45) {}

    HeroKind kind() const { return kind_; }
    const char* id() const { return HERO_SPECS[static_cast<int>(kind_)].id; }
    int col() const { return col_; }
    double anim() const { return anim_; }

    void stepHero(double dt, GameEngine& engine, bool laneHasThreat);
};

class Malware : public Entity {
private:
    MalwareKind kind_;
    const char* id_;
    double baseSpeed_;
    int atkDmg_;
    double slowRes_;
    double atkTimer_ = 0.0;
    double slowTimer_ = 0.0;
    double phase_ = 0.0;

public:
    Malware(MalwareKind kind, int lane, double hpScale)
        : Entity(lane, GRID_X + COLS * CELL_W + 28.0,
                 GRID_Y + lane * CELL_H + CELL_H * 0.5, 100),
          kind_(kind) {
        switch (kind) {
            case MalwareKind::Worm:
                id_ = "worm";       maxHp_ = hp_ = static_cast<int>(std::round(100 * hpScale)); baseSpeed_ = 36.0; atkDmg_ = 20; slowRes_ = 0.00; break;
            case MalwareKind::Trojan:
                id_ = "trojan";     maxHp_ = hp_ = static_cast<int>(std::round(75  * hpScale)); baseSpeed_ = 70.0; atkDmg_ = 24; slowRes_ = 0.10; break;
            case MalwareKind::Ransomware:
                id_ = "ransomware"; maxHp_ = hp_ = static_cast<int>(std::round(340 * hpScale)); baseSpeed_ = 21.0; atkDmg_ = 45; slowRes_ = 0.25; break;
            case MalwareKind::Spyware:
                id_ = "spyware";    maxHp_ = hp_ = static_cast<int>(std::round(135 * hpScale)); baseSpeed_ = 50.0; atkDmg_ = 22; slowRes_ = 0.65; break;
            case MalwareKind::Ddos:
                id_ = "ddos";       maxHp_ = hp_ = static_cast<int>(std::round(55  * hpScale)); baseSpeed_ = 62.0; atkDmg_ = 15; slowRes_ = 0.00; break;
            case MalwareKind::Boss:
                id_ = "boss";       maxHp_ = hp_ = static_cast<int>(std::round(680 * hpScale)); baseSpeed_ = 17.0; atkDmg_ = 70; slowRes_ = 0.50; break;
        }
    }

    MalwareKind kind() const { return kind_; }
    const char* id() const { return id_; }
    bool isSlowed() const { return slowTimer_ > 0.0; }
    double phase() const { return phase_; }

    void applySlow(double dur) {
        slowTimer_ = std::max(slowTimer_, dur * (1.0 - slowRes_));
    }

    void stepMalware(double dt, Hero* heroInCell) {
        Entity::update(dt);
        phase_ += dt * (isSlowed() ? 3.5 : 7.0);
        if (slowTimer_ > 0.0) slowTimer_ = std::max(0.0, slowTimer_ - dt);

        if (heroInCell && std::abs(x_ - heroInCell->x()) <= 38.0) {
            atkTimer_ += dt;
            if (atkTimer_ >= 0.95) {
                atkTimer_ = 0.0;
                heroInCell->takeDamage(atkDmg_);
            }
        } else {
            double spd = isSlowed() ? baseSpeed_ * 0.45 : baseSpeed_;
            x_ -= spd * dt;
        }
    }
};

class Projectile : public Entity {
private:
    ProjectileKind kind_;
    const char* id_;
    double speed_;
    int damage_;
    bool splash_;

public:
    Projectile(ProjectileKind kind, int lane, double x, double y, double speed, int damage, bool splash)
        : Entity(lane, x, y, 1), kind_(kind), speed_(speed), damage_(damage), splash_(splash) {
        id_ = (kind == ProjectileKind::Bolt) ? "bolt" : (kind == ProjectileKind::Cryo ? "cryo" : "emp");
    }

    ProjectileKind kind() const { return kind_; }
    const char* id() const { return id_; }
    int damage() const { return damage_; }
    bool splash() const { return splash_; }
    void consume() { hp_ = 0; }

    void update(double dt) override {
        Entity::update(dt);
        x_ += speed_ * dt;
        if (x_ > GRID_X + COLS * CELL_W + 45.0) hp_ = 0;
    }
};

class GameEngine {
private:
    GameStatus status_ = GameStatus::Playing;
    int bandwidth_ = 150;
    double skyOrbTimer_ = 4.5;
    double waveClock_ = 0.0;
    int waveIdx_ = 0;
    int score_ = 0;
    int kills_ = 0;
    int nextOrbId_ = 1;

    double cooldowns_[5]{};
    std::unique_ptr<Hero> grid_[LANES][COLS];
    std::vector<std::unique_ptr<Malware>> malware_;
    std::vector<std::unique_ptr<Projectile>> projectiles_;
    std::vector<BandwidthOrb> orbs_;
    std::vector<LaneSweeper> sweepers_;
    std::vector<WavePlan> waves_;
    std::vector<ParticleEvent> events_;

    static int kindIndex(const std::string& id) {
        if (id == "miner") return 0;
        if (id == "turret") return 1;
        if (id == "firewall") return 2;
        if (id == "cryo") return 3;
        if (id == "emp") return 4;
        return -1;
    }

public:
    GameEngine() { reset(); }

    void reset() {
        status_ = GameStatus::Playing;
        bandwidth_ = 150;
        skyOrbTimer_ = 4.5;
        waveClock_ = 0.0;
        waveIdx_ = 0;
        score_ = 0;
        kills_ = 0;
        nextOrbId_ = 1;
        for (int i = 0; i < 5; ++i) cooldowns_[i] = 0.0;
        for (int r = 0; r < LANES; ++r)
            for (int c = 0; c < COLS; ++c)
                grid_[r][c].reset();

        malware_.clear();
        projectiles_.clear();
        orbs_.clear();
        events_.clear();
        sweepers_.clear();
        for (int r = 0; r < LANES; ++r) {
            sweepers_.push_back({r, GRID_X - 36.0, true, false});
        }

        waves_ = {
            {1, "PORT SCAN RECON", 1.00, 28.0, {
                {2.5, 2, MalwareKind::Worm}, {8.0, 1, MalwareKind::Worm}, {13.5, 3, MalwareKind::Worm},
                {18.0, 0, MalwareKind::Worm}, {19.2, 4, MalwareKind::Worm}, {24.0, 2, MalwareKind::Worm}
            }},
            {2, "TROJAN INFILTRATION", 1.08, 28.0, {
                {2.0, 1, MalwareKind::Worm}, {5.5, 3, MalwareKind::Trojan}, {9.5, 0, MalwareKind::Worm},
                {12.0, 2, MalwareKind::Trojan}, {15.5, 4, MalwareKind::Worm}, {18.0, 1, MalwareKind::Trojan},
                {21.0, 2, MalwareKind::Worm}, {22.5, 3, MalwareKind::Trojan}
            }},
            {3, "DDOS & SPYWARE SURGE", 1.15, 30.0, {
                {2.0, 0, MalwareKind::Spyware}, {5.0, 2, MalwareKind::Ddos}, {6.0, 2, MalwareKind::Ddos},
                {7.0, 2, MalwareKind::Ddos}, {10.5, 4, MalwareKind::Spyware}, {13.5, 1, MalwareKind::Trojan},
                {16.5, 3, MalwareKind::Ddos}, {17.5, 3, MalwareKind::Ddos}, {20.5, 0, MalwareKind::Worm},
                {21.5, 4, MalwareKind::Trojan}, {24.5, 2, MalwareKind::Spyware}
            }},
            {4, "RANSOMWARE SIEGE", 1.24, 32.0, {
                {2.0, 2, MalwareKind::Ransomware}, {6.0, 0, MalwareKind::Trojan}, {9.0, 4, MalwareKind::Spyware},
                {12.5, 1, MalwareKind::Ransomware}, {15.5, 3, MalwareKind::Ddos}, {16.4, 3, MalwareKind::Ddos},
                {19.0, 2, MalwareKind::Trojan}, {22.0, 4, MalwareKind::Ransomware}, {25.0, 0, MalwareKind::Spyware},
                {26.5, 1, MalwareKind::Trojan}
            }},
            {5, "ZERO-DAY CORE ASSAULT", 1.35, 35.0, {
                {2.0, 1, MalwareKind::Spyware}, {4.5, 3, MalwareKind::Ransomware}, {7.5, 2, MalwareKind::Boss},
                {11.0, 0, MalwareKind::Ddos}, {11.9, 0, MalwareKind::Ddos}, {12.8, 4, MalwareKind::Ddos},
                {15.5, 1, MalwareKind::Trojan}, {18.5, 3, MalwareKind::Spyware}, {21.5, 4, MalwareKind::Ransomware},
                {24.0, 0, MalwareKind::Trojan}, {26.0, 2, MalwareKind::Ransomware}, {28.5, 1, MalwareKind::Ddos},
                {29.8, 3, MalwareKind::Trojan}
            }}
        };
    }

    void spawnOrb(double x, double startY, double targetY, int value) {
        orbs_.push_back({nextOrbId_++, x, startY, targetY, value, 9.5, false, 0.0});
    }

    void spawnProjectile(ProjectileKind kind, int lane, double x, double y, double speed, int dmg, bool splash) {
        projectiles_.push_back(std::make_unique<Projectile>(kind, lane, x, y, speed, dmg, splash));
    }

    bool deployHero(int row, int col, const std::string& heroId) {
        int idx = kindIndex(heroId);
        if (status_ != GameStatus::Playing || idx < 0) return false;
        if (row < 0 || row >= LANES || col < 0 || col >= COLS) return false;
        if (grid_[row][col] != nullptr) return false;

        const HeroSpec& spec = HERO_SPECS[idx];
        if (bandwidth_ < spec.cost || cooldowns_[idx] > 0.0) return false;

        bandwidth_ -= spec.cost;
        cooldowns_[idx] = spec.recharge;
        auto h = std::make_unique<Hero>(spec.kind, row, col);
        events_.push_back({h->x(), h->y(), spec.id, 10});
        grid_[row][col] = std::move(h);
        return true;
    }

    bool salvageHero(int row, int col) {
        if (status_ != GameStatus::Playing) return false;
        if (row < 0 || row >= LANES || col < 0 || col >= COLS) return false;
        if (!grid_[row][col]) return false;

        int idx = static_cast<int>(grid_[row][col]->kind());
        bandwidth_ += HERO_SPECS[idx].cost / 2;
        events_.push_back({grid_[row][col]->x(), grid_[row][col]->y(), "salvage", 10});
        grid_[row][col].reset();
        return true;
    }

    bool collectOrb(int orbId) {
        for (auto& orb : orbs_) {
            if (orb.id == orbId && !orb.collected) {
                orb.collected = true;
                bandwidth_ += orb.value;
                events_.push_back({orb.x, orb.y, "orb", 8});
                return true;
            }
        }
        return false;
    }

    void step(double dt) {
        events_.clear();
        if (status_ != GameStatus::Playing) return;
        dt = std::clamp(dt, 0.0, 0.1);

        for (int i = 0; i < 5; ++i) {
            if (cooldowns_[i] > 0.0) cooldowns_[i] = std::max(0.0, cooldowns_[i] - dt);
        }

        skyOrbTimer_ -= dt;
        if (skyOrbTimer_ <= 0.0) {
            skyOrbTimer_ = 7.5;
            double rx = GRID_X + 60.0 + (std::rand() % static_cast<int>(COLS * CELL_W - 120));
            double ty = GRID_Y + 60.0 + (std::rand() % static_cast<int>(LANES * CELL_H - 120));
            spawnOrb(rx, 110.0, ty, 25);
        }

        for (auto& orb : orbs_) {
            if (orb.collected) {
                orb.x += (85.0 - orb.x) * dt * 7.0;
                orb.y += (55.0 - orb.y) * dt * 7.0;
                orb.collectAnim += dt;
            } else {
                if (orb.y < orb.targetY) orb.y = std::min(orb.targetY, orb.y + 65.0 * dt);
                orb.life -= dt;
            }
        }
        orbs_.erase(std::remove_if(orbs_.begin(), orbs_.end(), [](const BandwidthOrb& o) {
            return (o.collected && o.collectAnim > 0.35) || (!o.collected && o.life <= 0.0);
        }), orbs_.end());

        WavePlan& wave = waves_[waveIdx_];
        waveClock_ += dt;
        bool allSpawned = true;
        for (auto& ev : wave.events) {
            if (!ev.spawned) {
                if (waveClock_ >= ev.time) {
                    malware_.push_back(std::make_unique<Malware>(ev.kind, ev.lane, wave.hpScale));
                    ev.spawned = true;
                } else {
                    allSpawned = false;
                }
            }
        }

        bool laneThreat[LANES]{false, false, false, false, false};
        for (const auto& m : malware_) {
            if (m->isAlive() && m->x() <= GRID_X + COLS * CELL_W + 20.0) {
                laneThreat[m->lane()] = true;
            }
        }

        for (int r = 0; r < LANES; ++r) {
            for (int c = 0; c < COLS; ++c) {
                if (grid_[r][c]) {
                    grid_[r][c]->stepHero(dt, *this, laneThreat[r]);
                    if (!grid_[r][c]->isAlive()) {
                        events_.push_back({grid_[r][c]->x(), grid_[r][c]->y(), "death", 12});
                        grid_[r][c].reset();
                    }
                }
            }
        }

        for (auto& p : projectiles_) {
            if (!p->isAlive()) continue;
            p->update(dt);
            for (auto& m : malware_) {
                if (!m->isAlive() || m->lane() != p->lane()) continue;
                if (std::abs(p->x() - m->x()) <= 26.0) {
                    if (p->splash()) {
                        events_.push_back({m->x(), m->y(), "emp", 14});
                        for (auto& t : malware_) {
                            if (t->isAlive() && t->lane() == p->lane() && std::abs(t->x() - m->x()) <= 115.0) {
                                t->takeDamage(p->damage());
                                if (!t->isAlive()) {
                                    score_ += (t->kind() == MalwareKind::Boss) ? 500 : 100;
                                    ++kills_;
                                }
                            }
                        }
                    } else {
                        m->takeDamage(p->damage());
                        events_.push_back({p->x(), p->y() - 6.0, p->id(), 6});
                        if (p->kind() == ProjectileKind::Cryo) m->applySlow(3.2);
                        if (!m->isAlive()) {
                            score_ += (m->kind() == MalwareKind::Boss) ? 500 : 100;
                            ++kills_;
                        }
                    }
                    p->consume();
                    break;
                }
            }
        }

        for (auto& sw : sweepers_) {
            if (!sw.active || !sw.triggered) continue;
            sw.x += 560.0 * dt;
            for (auto& m : malware_) {
                if (m->isAlive() && m->lane() == sw.lane && std::abs(m->x() - sw.x) <= 42.0) {
                    m->takeDamage(9999);
                    ++kills_;
                    events_.push_back({m->x(), m->y(), "sweeper", 12});
                }
            }
            if (sw.x > GRID_X + COLS * CELL_W + 60.0) sw.active = false;
        }

        for (auto& m : malware_) {
            if (!m->isAlive()) continue;
            int col = static_cast<int>(std::floor((m->x() - GRID_X) / CELL_W));
            Hero* heroInCell = (col >= 0 && col < COLS) ? grid_[m->lane()][col].get() : nullptr;
            m->stepMalware(dt, heroInCell);

            if (m->x() <= GRID_X - 8.0) {
                LaneSweeper& sw = sweepers_[m->lane()];
                if (sw.active && !sw.triggered) {
                    sw.triggered = true;
                } else if (!sw.active) {
                    status_ = GameStatus::GameOver;
                    return;
                }
            }
        }

        projectiles_.erase(std::remove_if(projectiles_.begin(), projectiles_.end(),
            [](const std::unique_ptr<Projectile>& p) { return !p->isAlive(); }), projectiles_.end());
        malware_.erase(std::remove_if(malware_.begin(), malware_.end(),
            [](const std::unique_ptr<Malware>& m) { return !m->isAlive(); }), malware_.end());

        if (allSpawned && malware_.empty()) {
            if (waveIdx_ + 1 >= static_cast<int>(waves_.size())) {
                status_ = GameStatus::Victory;
            } else {
                ++waveIdx_;
                waveClock_ = 0.0;
            }
        }
    }

    std::string toJson() const {
        const WavePlan& w = waves_[waveIdx_];
        std::ostringstream oss;
        oss << "{\"status\":\""
            << (status_ == GameStatus::Playing ? "playing" : (status_ == GameStatus::Victory ? "victory" : "gameover"))
            << "\",\"bandwidth\":" << bandwidth_
            << ",\"score\":" << score_
            << ",\"kills\":" << kills_
            << ",\"wave\":{\"number\":" << w.number << ",\"total\":" << waves_.size()
            << ",\"name\":\"" << w.name << "\",\"clock\":" << waveClock_
            << ",\"duration\":" << w.duration << "}"
            << ",\"cooldowns\":[";
        for (int i = 0; i < 5; ++i) oss << (i ? "," : "") << cooldowns_[i];
        oss << "],\"grid\":[";
        bool firstHero = true;
        for (int r = 0; r < LANES; ++r) {
            for (int c = 0; c < COLS; ++c) {
                const auto& h = grid_[r][c];
                if (!h) continue;
                if (!firstHero) oss << ",";
                firstHero = false;
                oss << "{\"id\":\"" << h->id() << "\",\"lane\":" << r << ",\"col\":" << c
                    << ",\"x\":" << h->x() << ",\"y\":" << h->y()
                    << ",\"hp\":" << h->hp() << ",\"maxHp\":" << h->maxHp()
                    << ",\"flash\":" << (h->hitFlash() > 0.0 ? "true" : "false")
                    << ",\"anim\":" << h->anim() << "}";
            }
        }
        oss << "],\"malware\":[";
        for (size_t i = 0; i < malware_.size(); ++i) {
            const auto& m = malware_[i];
            if (i) oss << ",";
            oss << "{\"id\":\"" << m->id() << "\",\"lane\":" << m->lane()
                << ",\"x\":" << m->x() << ",\"y\":" << m->y()
                << ",\"hp\":" << m->hp() << ",\"maxHp\":" << m->maxHp()
                << ",\"slowed\":" << (m->isSlowed() ? "true" : "false")
                << ",\"flash\":" << (m->hitFlash() > 0.0 ? "true" : "false")
                << ",\"phase\":" << m->phase() << "}";
        }
        oss << "],\"projectiles\":[";
        for (size_t i = 0; i < projectiles_.size(); ++i) {
            const auto& p = projectiles_[i];
            if (i) oss << ",";
            oss << "{\"id\":\"" << p->id() << "\",\"lane\":" << p->lane()
                << ",\"x\":" << p->x() << ",\"y\":" << p->y() << "}";
        }
        oss << "],\"orbs\":[";
        for (size_t i = 0; i < orbs_.size(); ++i) {
            const auto& o = orbs_[i];
            if (i) oss << ",";
            oss << "{\"id\":" << o.id << ",\"x\":" << o.x << ",\"y\":" << o.y
                << ",\"value\":" << o.value << ",\"collected\":" << (o.collected ? "true" : "false") << "}";
        }
        oss << "],\"sweepers\":[";
        for (size_t i = 0; i < sweepers_.size(); ++i) {
            const auto& s = sweepers_[i];
            if (i) oss << ",";
            oss << "{\"lane\":" << s.lane << ",\"x\":" << s.x
                << ",\"active\":" << (s.active ? "true" : "false") << "}";
        }
        oss << "],\"events\":[";
        for (size_t i = 0; i < events_.size(); ++i) {
            const auto& e = events_[i];
            if (i) oss << ",";
            oss << "{\"x\":" << e.x << ",\"y\":" << e.y
                << ",\"kind\":\"" << e.kind << "\",\"count\":" << e.count << "}";
        }
        oss << "]}\n";
        return oss.str();
    }
};

void Hero::stepHero(double dt, GameEngine& engine, bool laneHasThreat) {
    Entity::update(dt);
    timer_ += dt;
    if (anim_ > 0.0) anim_ = std::max(0.0, anim_ - dt * 3.2);

    if (kind_ == HeroKind::Miner) {
        if (timer_ >= cooldown_) {
            timer_ = 0.0;
            anim_ = 1.0;
            engine.spawnOrb(x_ + 14.0, y_ - 18.0, y_ + 18.0, 25);
        }
    } else if (kind_ == HeroKind::Turret && laneHasThreat && timer_ >= cooldown_) {
        timer_ = 0.0;
        anim_ = 1.0;
        engine.spawnProjectile(ProjectileKind::Bolt, lane_, x_ + 26.0, y_, 380.0, 28, false);
    } else if (kind_ == HeroKind::Cryo && laneHasThreat && timer_ >= cooldown_) {
        timer_ = 0.0;
        anim_ = 1.0;
        engine.spawnProjectile(ProjectileKind::Cryo, lane_, x_ + 26.0, y_, 350.0, 18, false);
    } else if (kind_ == HeroKind::Emp && laneHasThreat && timer_ >= cooldown_) {
        timer_ = 0.0;
        anim_ = 1.0;
        engine.spawnProjectile(ProjectileKind::Emp, lane_, x_ + 26.0, y_, 310.0, 55, true);
    }
}

} // namespace zdd

int main() {
    std::srand(static_cast<unsigned int>(std::time(nullptr)));
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    zdd::GameEngine engine;
    std::string line;

    while (std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd)) continue;

        if (cmd == "TICK") {
            double dt = 0.016;
            iss >> dt;
            engine.step(dt);
            std::cout << engine.toJson() << std::flush;
        } else if (cmd == "DEPLOY") {
            int r = 0, c = 0;
            std::string heroId;
            if (iss >> r >> c >> heroId) engine.deployHero(r, c, heroId);
            std::cout << engine.toJson() << std::flush;
        } else if (cmd == "SALVAGE") {
            int r = 0, c = 0;
            if (iss >> r >> c) engine.salvageHero(r, c);
            std::cout << engine.toJson() << std::flush;
        } else if (cmd == "ORB") {
            int id = 0;
            if (iss >> id) engine.collectOrb(id);
            std::cout << engine.toJson() << std::flush;
        } else if (cmd == "RESET") {
            engine.reset();
            std::cout << engine.toJson() << std::flush;
        } else if (cmd == "QUIT") {
            break;
        }
    }
    return 0;
}