#include "core/projectiles.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

bool approx(double a, double b, double eps = 1e-6) {
    return std::fabs(a - b) <= eps;
}

std::string readTextFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        std::cerr << "FAIL: unable to open " << path.string() << "\n";
        std::exit(1);
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int gFailures = 0;

void check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "FAIL: " << msg << "\n";
        ++gFailures;
    }
}

void runSynthetic() {
    constexpr const char* kSample = R"sss(
object ProjectileCollision
{
    set Particle00 "dirt:[p_dirt]"
    set Overlay00  "dirt:[o_dirt]"
    set Model00    "dirt:[]"
}
object ProjBullet:ProjectileCollision
{
    set Sound00 "dirt:[ps-bhit-dirt01]"
}
object Projectile
{
    set IsSonic 0
    set IsRailgun 0
    set CanCollide 1
    set SpreadAngle 0.0
    set SpreadShots 1
    set Velocity 1000
    set Deceleration 1000
    set EnergyOfVelocity 0.5
    set Drift 0.05
    set DropAcceleration 20
    set StateChangePercent 0.5
    set DmgNonKZMin 0.05
    set DmgNonKZMax 0.50
    set DmgKZMin 0.50
    set DmgKZMax 300.00
    set DmgHeadMin 1.50
    set DmgHeadMax 2.00
    set DmgType 1
    set LifeSpan 15.0
    set Floating 0
    set SpriteAct 0
    set GroundSpan 30.0
    set ActorSpan 0.0001
    set GrowPS 0.0
}
object ShotgunProj:Projectile
{
    set Velocity 1500
    set Deceleration 5
    set Drift 0.1
    set DropAcceleration 40
    set StateChangePercent 0
    set DmgNonKZMin 0
    set DmgNonKZMax 0
    set DmgKZMin 0
    set DmgKZMax 0
    set DmgHeadMin 60
    set DmgHeadMax 80
    set DmgType 1
    set SpreadAngle 3.0
    set SpreadShots 5
    set Name "Shotgun"
    set Price 500
    set Range 40
    set Stun 60
    set Ammo 80
    set BaseEpisode 1
    set SubEpisode 1
}
object TrankProj:Projectile
{
    set Velocity 250
    set Deceleration 5
    set DropAcceleration 40
    set DmgNonKZMin 0
    set DmgNonKZMax 0
    set DmgKZMin 0
    set DmgKZMax 0
    set DmgHeadMin 175
    set DmgHeadMax 275
    set DmgType 2
    set ActorSpan 600
    set Name "Tranq Pistol"
    set Price 0
    set Range 25
    set Stun 30
    set Ammo 50
}
object SonicVisible:Projectile
{
    set IsSonic 1
    set Velocity 50
    set Deceleration 0
    set Drift 0.0
    set DropAcceleration 0
    set DmgHeadMin 250
    set DmgHeadMax 350
    set DmgType 2
    set LifeSpan 1.0
    set Floating 1
    set SpriteAct 1
    set GroundSpan 0.0001
    set GrowPS 1
    set CanCollide 0
}
)sss";

    const pp::ProjectileScript script = pp::parseProjectileScript(kSample);
    check(script.collisionSchemes.size() == 2u, "expected 2 collision schemes");
    check(script.projectiles.size() == 4u, "expected 4 projectile specs");

    const auto* base = script.findById("Projectile");
    check(base != nullptr, "missing Projectile base");
    if (base) {
        check(approx(base->velocity, 1000.0), "base velocity");
        check(approx(base->deceleration, 1000.0), "base deceleration");
        check(approx(base->dropAcceleration, 20.0), "base dropAcceleration");
        check(approx(base->dmgKz.max, 300.0), "base dmgKz.max");
        check(base->dmgType == pp::ProjectileDamageType::Wound, "base dmgType Wound");
        check(!base->ui.hasUiMetadata, "base has no UI metadata");
    }

    const auto* shotgun = script.findById("shotgunproj");
    check(shotgun != nullptr, "case-insensitive lookup ShotgunProj");
    if (shotgun) {
        check(approx(shotgun->velocity, 1500.0), "shotgun velocity");
        check(approx(shotgun->spreadAngleDeg, 3.0), "shotgun spreadAngleDeg");
        check(shotgun->spreadShots == 5, "shotgun spreadShots");
        check(approx(shotgun->dmgHead.min, 60.0) && approx(shotgun->dmgHead.max, 80.0), "shotgun dmgHead");
        check(approx(shotgun->lifeSpan, 15.0), "shotgun inherited lifeSpan");
        check(shotgun->canCollide, "shotgun inherited canCollide");
        check(shotgun->ui.hasUiMetadata, "shotgun has UI metadata");
        check(shotgun->ui.uiRangeBar == 40 && shotgun->ui.uiStunBar == 60 && shotgun->ui.uiAmmoBar == 80,
              "shotgun UI bars kept separate from sim fields");
        check(shotgun->ui.price == 500, "shotgun price");
    }

    const auto* trank = script.findByDisplayName("Tranq Pistol");
    check(trank != nullptr, "lookup by display name");
    if (trank) {
        check(trank->dmgType == pp::ProjectileDamageType::Tranquilize, "trank dmgType");
        check(approx(trank->velocity, 250.0), "trank velocity");
        check(approx(trank->actorSpan, 600.0), "trank actorSpan");
        check(approx(trank->dmgHead.min, 175.0) && approx(trank->dmgHead.max, 275.0), "trank dmgHead");
    }

    const auto* sonicVis = script.findById("SonicVisible");
    check(sonicVis != nullptr, "missing SonicVisible");
    if (sonicVis) {
        check(sonicVis->isSonic, "sonicVis isSonic");
        check(!sonicVis->canCollide, "sonicVis canCollide false");
        check(sonicVis->floating && sonicVis->spriteAct, "sonicVis floating/spriteAct");
        check(approx(sonicVis->deceleration, 0.0) && approx(sonicVis->dropAcceleration, 0.0),
              "sonicVis zero drag/drop preserved");
        check(!sonicVis->ui.hasUiMetadata, "sonicVis has no shop UI metadata");
    }

    // Verify collision scheme inheritance
    bool foundBullet = false;
    for (const auto& cs : script.collisionSchemes) {
        if (cs.id == "ProjBullet") {
            foundBullet = true;
            check(cs.particles.count("particle00") == 1u, "ProjBullet inherited Particle00");
            check(cs.sounds.count("sound00") == 1u, "ProjBullet Sound00");
        }
    }
    check(foundBullet, "missing ProjBullet collision scheme");
}

void runCorpus(const std::filesystem::path& sssRoot) {
    const std::filesystem::path path = sssRoot / "Projectiles.sss";
    const pp::ProjectileScript script = pp::parseProjectileScript(readTextFile(path));

    check(script.collisionSchemes.size() == 3u, "corpus expected 3 collision schemes");
    check(script.projectiles.size() == 12u, "corpus expected Projectile base + 11 derived specs");

    const auto* rail = script.findById("RailProj");
    check(rail != nullptr, "corpus missing RailProj");
    if (rail) {
        check(rail->isRailgun, "corpus RailProj isRailgun");
        check(approx(rail->velocity, 2000.0), "corpus RailProj velocity");
        check(approx(rail->dmgHead.min, 1000.0) && approx(rail->dmgHead.max, 2000.0), "corpus RailProj dmgHead");
        check(rail->dmgType == pp::ProjectileDamageType::Wound, "corpus RailProj dmgType");
        check(rail->ui.uiRangeBar == 100 && rail->ui.uiStunBar == 100 && rail->ui.uiAmmoBar == 80,
              "corpus RailProj UI bars");
    }

    const auto* rifle = script.findById("RifleProj");
    check(rifle != nullptr, "corpus missing RifleProj");
    if (rifle) {
        check(approx(rifle->velocity, 900.0), "corpus RifleProj velocity");
        check(approx(rifle->dmgHead.min, 400.0) && approx(rifle->dmgHead.max, 500.0), "corpus RifleProj dmgHead");
    }

    const auto* shotgun = script.findById("ShotgunProj");
    check(shotgun != nullptr, "corpus missing ShotgunProj");
    if (shotgun) {
        check(approx(shotgun->velocity, 1500.0), "corpus ShotgunProj velocity");
        check(approx(shotgun->spreadAngleDeg, 3.0) && shotgun->spreadShots == 5, "corpus ShotgunProj spread");
        check(approx(shotgun->dmgHead.min, 60.0) && approx(shotgun->dmgHead.max, 80.0), "corpus ShotgunProj dmgHead");
    }

    const auto* electro = script.findById("ElectroProj");
    check(electro != nullptr, "corpus missing ElectroProj");
    if (electro) {
        check(approx(electro->velocity, 500.0), "corpus ElectroProj velocity");
        check(electro->dmgType == pp::ProjectileDamageType::Tranquilize, "corpus ElectroProj dmgType");
        check(approx(electro->dmgHead.min, 100.0) && approx(electro->dmgHead.max, 200.0), "corpus ElectroProj dmgHead");
    }

    const auto* foam = script.findById("FoamProj");
    check(foam != nullptr, "corpus missing FoamProj");
    if (foam) {
        check(foam->dmgType == pp::ProjectileDamageType::Foam, "corpus FoamProj dmgType");
    }

    const auto* shrink = script.findById("ShrinkProj");
    check(shrink != nullptr, "corpus missing ShrinkProj");
    if (shrink) {
        check(shrink->dmgType == pp::ProjectileDamageType::Shrink, "corpus ShrinkProj dmgType");
        check(approx(shrink->velocity, 300.0), "corpus ShrinkProj velocity");
    }

    const auto* sonic = script.findById("SonicProj");
    check(sonic != nullptr, "corpus missing SonicProj");
    if (sonic) {
        check(approx(sonic->velocity, 50.0) && approx(sonic->deceleration, 0.0), "corpus SonicProj velocity/decel");
        check(approx(sonic->spreadAngleDeg, 2.0) && sonic->spreadShots == 5, "corpus SonicProj spread");
        check(approx(sonic->lifeSpan, 1.0) && sonic->floating && sonic->spriteAct, "corpus SonicProj flags");
        check(sonic->dmgType == pp::ProjectileDamageType::Tranquilize, "corpus SonicProj dmgType");
    }

    const auto* stasis = script.findById("StasisProj");
    check(stasis != nullptr, "corpus missing StasisProj");
    if (stasis) {
        check(stasis->dmgType == pp::ProjectileDamageType::Stun, "corpus StasisProj dmgType");
        check(approx(stasis->velocity, 300.0), "corpus StasisProj velocity");
    }

    const auto* trank = script.findById("TrankProj");
    check(trank != nullptr, "corpus missing TrankProj");
    if (trank) {
        check(approx(trank->velocity, 250.0), "corpus TrankProj velocity");
        check(approx(trank->dmgHead.min, 175.0) && approx(trank->dmgHead.max, 275.0), "corpus TrankProj dmgHead");
        check(trank->dmgType == pp::ProjectileDamageType::Tranquilize, "corpus TrankProj dmgType");
        check(approx(trank->actorSpan, 600.0), "corpus TrankProj actorSpan");
    }

    const auto* trankRifle = script.findById("TrankRifleProj");
    check(trankRifle != nullptr, "corpus missing TrankRifleProj");
    if (trankRifle) {
        check(approx(trankRifle->velocity, 900.0), "corpus TrankRifleProj velocity");
        check(approx(trankRifle->dmgHead.min, 250.0) && approx(trankRifle->dmgHead.max, 350.0),
              "corpus TrankRifleProj dmgHead");
        check(trankRifle->dmgType == pp::ProjectileDamageType::Tranquilize, "corpus TrankRifleProj dmgType");
        check(approx(trankRifle->actorSpan, 600.0), "corpus TrankRifleProj actorSpan");
    }
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 1) {
        runSynthetic();
    } else if (argc == 3 && std::string(argv[1]) == "--sss") {
        runCorpus(argv[2]);
    } else {
        std::cerr << "usage: PreyProjectilesTests [--sss <dir>]\n";
        return 2;
    }

    if (gFailures != 0) {
        std::cerr << gFailures << " failure(s)\n";
        return 1;
    }
    std::cout << "ok (" << (argc == 1 ? "synthetic" : "corpus") << ")\n";
    return 0;
}
