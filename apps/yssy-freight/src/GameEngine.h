#pragma once

#include <cmath>
#include <cstdio>

#include "GameTypes.h"
#include "Palette.h"

namespace yssy {

inline void resetRun(GameState& s) {
    s.mode = GameMode::Playing;
    s.planeX = 64.0f;
    s.planeY = 98.0f;
    s.planeVx = 0.0f;
    s.planeVy = 0.0f;
    s.pitch = 0.0f;
    s.hull = s.maxHull;
    s.fuel = 100.0f;
    s.invulnTimer = 1.2f;
    s.flareCharge = 100.0f;
    s.flareWaveR = 0.0f;

    s.score = 0;
    s.sector = 1;
    s.themeIdx = 0;
    s.combo = 1;
    s.comboTimer = 0.0f;
    s.cargoDelivered = 0;
    s.sectorDist = 0.0f;
    s.sectorLength = 1350.0f;

    s.runwayX = 360.0f;
    s.touchedDown = false;
    s.touchdownQuality = 0.0f;
    s.landingTimer = 0.0f;
    s.landingGrade[0] = '\0';

    s.spawnTimer = 0.55f;
    s.hazardTimer = 1.35f;
    s.lightningFlash = 0.0f;
    s.shakeTimer = 0.0f;
    s.shakeMag = 0.0f;
    s.hitFlash = 0.0f;
    s.hitStop = 0.0f;
    s.modeTimer = 0.0f;

    for (int i = 0; i < kMaxEntities; ++i) s.entities[i].active = false;
    for (int i = 0; i < kMaxParticles; ++i) s.particles[i].active = false;
    for (int i = 0; i < kMaxPopups; ++i) s.popups[i].active = false;
    for (int i = 0; i < kTrailLen; ++i) s.trail[i].valid = false;
    s.trailHead = 0;

    s.triggerSfx(GameState::SfxStart);
}

inline void advanceSector(GameState& s) {
    s.sector++;
    if (s.sector > s.bestSector) s.bestSector = s.sector;
    s.themeIdx = static_cast<uint8_t>((s.sector - 1) % 4);
    s.sectorDist = 0.0f;
    s.sectorLength = 1350.0f + (s.sector - 1) * 180.0f;
    if (s.sectorLength > 2400.0f) s.sectorLength = 2400.0f;

    s.mode = GameMode::Playing;
    s.planeX = 64.0f;
    s.planeY = 96.0f;
    s.planeVx = 0.0f;
    s.planeVy = 0.0f;
    s.pitch = 0.0f;
    s.fuel = 100.0f;
    s.flareCharge = 100.0f;
    s.invulnTimer = 1.4f;
    s.touchedDown = false;
    s.runwayX = 360.0f;
    s.spawnTimer = 0.6f;
    s.hazardTimer = 1.1f;

    for (int i = 0; i < kMaxEntities; ++i) s.entities[i].active = false;
    s.addPopup(s.planeX + 20, s.planeY - 18, kThemes[s.themeIdx].shortCode, col::GoldBright);
    s.triggerSfx(GameState::SfxStart);
}

inline void spawnEntity(GameState& s, EntityKind kind, float x, float y, float vx, float vy, int8_t rad) {
    for (int i = 0; i < kMaxEntities; ++i) {
        if (!s.entities[i].active) {
            Entity& e = s.entities[i];
            e.active = true;
            e.kind = kind;
            e.x = x;
            e.y = y;
            e.vx = vx;
            e.vy = vy;
            e.radius = rad;
            e.phase = s.randRange(0.0f, 6.28f);
            e.scored = false;
            e.variant = static_cast<uint8_t>(s.rand01() * 3.0f);
            return;
        }
    }
}

inline void triggerFlare(GameState& s) {
    if (s.flareCharge < 100.0f) return;
    s.flareCharge = 0.0f;
    s.flareWaveR = 6.0f;
    s.flareWaveX = s.planeX + 12.0f;
    s.flareWaveY = s.planeY;
    s.shakeTimer = 0.22f;
    s.shakeMag = 3.5f;
    s.hitFlash = 0.35f;
    s.spawnBurst(s.flareWaveX, s.flareWaveY, col::FlareWhite, 14, 110.0f, 3);
    s.spawnBurst(s.flareWaveX, s.flareWaveY, col::FlareOrange, 10, 75.0f, 2);
    s.triggerSfx(GameState::SfxFlare);
}

inline void damagePlane(GameState& s, bool isStorm) {
    if (s.invulnTimer > 0.0f || s.mode == GameMode::GameOver) return;
    s.hull--;
    s.combo = 1;
    s.comboTimer = 0.0f;
    s.invulnTimer = 1.6f;
    s.shakeTimer = 0.30f;
    s.shakeMag = 5.0f;
    s.hitFlash = 0.45f;
    s.hitStop = 0.055f;
    s.spawnBurst(s.planeX + 8, s.planeY, isStorm ? col::Lightning : col::NavRed, 14, 90.0f, 2);
    s.spawnBurst(s.planeX + 8, s.planeY, col::FlareOrange, 8, 55.0f, 2);

    if (s.hull <= 0) {
        s.hull = 0;
        s.mode = GameMode::GameOver;
        s.modeTimer = 0.0f;
        s.triggerSfx(GameState::SfxGameOver);
    } else {
        s.addPopup(s.planeX + 4, s.planeY - 16, isStorm ? "ZAP!" : "HIT!", col::NavRed);
        s.triggerSfx(isStorm ? GameState::SfxThunder : GameState::SfxHit);
    }
}

inline void updateGame(GameState& s, const InputState& in, float dt) {
    if (dt > 0.08f) dt = 0.08f;
    s.animTime += dt;

    if (in.mutePressed) {
        s.muted = !s.muted;
    }

    // Visual timers always tick smoothly
    if (s.shakeTimer > 0.0f) {
        s.shakeTimer -= dt;
        if (s.shakeTimer < 0.0f) s.shakeTimer = 0.0f;
    }
    if (s.hitFlash > 0.0f) {
        s.hitFlash -= dt * 2.2f;
        if (s.hitFlash < 0.0f) s.hitFlash = 0.0f;
    }
    if (s.lightningFlash > 0.0f) {
        s.lightningFlash -= dt * 3.0f;
        if (s.lightningFlash < 0.0f) s.lightningFlash = 0.0f;
    }

    // TITLE SCREEN: lush autopilot cruise over Sydney!
    if (s.mode == GameMode::Title) {
        s.scrollDist += dt * 44.0f;
        s.planeX = 86.0f + sinf(s.animTime * 0.7f) * 14.0f;
        s.planeY = 98.0f + sinf(s.animTime * 1.4f) * 10.0f;
        s.pitch = cosf(s.animTime * 1.4f) * 0.35f;

        // Slowly cycle sky preview every 14 seconds on title screen
        s.themeIdx = static_cast<uint8_t>((static_cast<int>(s.animTime / 14.0f)) % 4);

        s.trailAccum += dt;
        if (s.trailAccum >= 0.045f) {
            s.trailAccum = 0.0f;
            s.trail[s.trailHead].x = s.planeX - 22.0f;
            s.trail[s.trailHead].y = s.planeY + 2.0f;
            s.trail[s.trailHead].valid = true;
            s.trailHead = static_cast<uint8_t>((s.trailHead + 1) % kTrailLen);
        }
        if (in.firePressed) {
            resetRun(s);
        }
        return;
    }

    if (s.mode == GameMode::Paused) {
        if (in.pausePressed || in.firePressed) {
            s.mode = GameMode::Playing;
            s.triggerSfx(GameState::SfxPause);
        }
        return;
    }

    if (s.mode == GameMode::GameOver) {
        s.modeTimer += dt;
        s.scrollDist += dt * 16.0f;
        // Particles keep drifting
        for (int i = 0; i < kMaxParticles; ++i) {
            Particle& p = s.particles[i];
            if (!p.active) continue;
            p.x += p.vx * dt;
            p.y += p.vy * dt;
            p.life -= dt;
            if (p.life <= 0.0f) p.active = false;
        }
        if (s.modeTimer > 0.45f && in.firePressed) {
            resetRun(s);
        }
        return;
    }

    if (s.mode == GameMode::SectorClear) {
        s.modeTimer += dt;
        s.scrollDist += dt * 18.0f;
        // Keep congratulatory particles shimmering
        for (int i = 0; i < kMaxParticles; ++i) {
            Particle& p = s.particles[i];
            if (!p.active) continue;
            p.x += p.vx * dt;
            p.y += p.vy * dt;
            p.life -= dt;
            if (p.life <= 0.0f) p.active = false;
        }
        if (s.modeTimer >= 2.6f || (s.modeTimer > 0.6f && in.firePressed)) {
            advanceSector(s);
        }
        return;
    }

    // Pause toggle during active play
    if (in.pausePressed && s.mode == GameMode::Playing) {
        s.mode = GameMode::Paused;
        s.triggerSfx(GameState::SfxPause);
        return;
    }

    // Micro hit-stop freeze for tactile arcade impact
    if (s.hitStop > 0.0f) {
        s.hitStop -= dt;
        return;
    }

    const float baseSpeed = 62.0f + (s.sector - 1) * 9.0f;
    const float worldSpeed = (baseSpeed > 118.0f) ? 118.0f : baseSpeed;
    s.scrollDist += worldSpeed * dt;

    // Night storm ambient lightning flashes
    if (s.themeIdx == 3 && s.rand01() < dt * 0.25f) {
        s.lightningFlash = 0.55f;
    }

    // Player movement — snappy arcade feel with gentle pitch tilt
    const float moveSpeedX = 112.0f;
    const float moveSpeedY = 104.0f;
    float targetVx = 0.0f;
    float targetVy = 0.0f;
    if (in.left)  targetVx -= moveSpeedX;
    if (in.right) targetVx += moveSpeedX;
    if (in.up)    targetVy -= moveSpeedY;
    if (in.down)  targetVy += moveSpeedY;

    const float accel = 11.5f * dt;
    s.planeVx += (targetVx - s.planeVx) * (accel > 1.0f ? 1.0f : accel);
    s.planeVy += (targetVy - s.planeVy) * (accel > 1.0f ? 1.0f : accel);

    s.planeX += s.planeVx * dt;
    s.planeY += s.planeVy * dt;

    if (s.planeX < 34.0f)  s.planeX = 34.0f;
    if (s.planeX > 210.0f) s.planeX = 210.0f;
    if (s.planeY < kMinPlaneY) s.planeY = kMinPlaneY;
    const float floorY = (s.mode == GameMode::Landing) ? (kRunwayY - 6.0f) : kMaxPlaneY;
    if (s.planeY > floorY) s.planeY = floorY;

    const float targetPitch = s.planeVy / moveSpeedY;
    s.pitch += (targetPitch - s.pitch) * (10.0f * dt > 1.0f ? 1.0f : 10.0f * dt);

    // Invulnerability, combo, and flare charge
    if (s.invulnTimer > 0.0f) {
        s.invulnTimer -= dt;
        if (s.invulnTimer < 0.0f) s.invulnTimer = 0.0f;
    }
    if (s.comboTimer > 0.0f) {
        s.comboTimer -= dt;
        if (s.comboTimer <= 0.0f) {
            s.combo = 1;
            s.comboTimer = 0.0f;
        }
    }
    if (s.flareCharge < 100.0f) {
        s.flareCharge += dt * 14.0f; // recharges in ~7 sec
        if (s.flareCharge > 100.0f) s.flareCharge = 100.0f;
    }

    // Flare pulse action
    if (in.firePressed && s.mode == GameMode::Playing) {
        triggerFlare(s);
    }

    // Expanding flare shockwave clears hazards!
    if (s.flareWaveR > 0.0f) {
        s.flareWaveR += dt * 260.0f;
        for (int i = 0; i < kMaxEntities; ++i) {
            Entity& e = s.entities[i];
            if (!e.active) continue;
            if (e.kind == EntityKind::BirdFlock || e.kind == EntityKind::RogueDrone || e.kind == EntityKind::StormCloud) {
                const float dx = e.x - s.flareWaveX;
                const float dy = e.y - s.flareWaveY;
                const float d = sqrtf(dx * dx + dy * dy);
                if (d <= s.flareWaveR + e.radius) {
                    s.spawnBurst(e.x, e.y, col::GoldBright, 8, 70.0f, 2);
                    s.addScore(100);
                    s.addPopup(e.x - 10, e.y - 6, "+100", col::FlareOrange);
                    e.active = false;
                }
            }
        }
        if (s.flareWaveR > 125.0f) {
            s.flareWaveR = 0.0f;
        }
    }

    // Contrail ribbon
    s.trailAccum += dt;
    if (s.trailAccum >= 0.035f) {
        s.trailAccum = 0.0f;
        s.trail[s.trailHead].x = s.planeX - 22.0f;
        s.trail[s.trailHead].y = s.planeY + 2.0f;
        s.trail[s.trailHead].valid = true;
        s.trailHead = static_cast<uint8_t>((s.trailHead + 1) % kTrailLen);
    }

    // Gentle fuel drain in flight
    if (s.mode == GameMode::Playing) {
        s.fuel -= dt * (2.6f + (s.sector - 1) * 0.25f);
        if (s.fuel <= 0.0f) {
            s.fuel = 0.0f;
            s.mode = GameMode::GameOver;
            s.modeTimer = 0.0f;
            s.addPopup(s.planeX, s.planeY - 18, "OUT OF FUEL", col::NavRed);
            s.triggerSfx(GameState::SfxGameOver);
            return;
        }

        // Advance distance toward YSSY Runway 34L!
        s.sectorDist += worldSpeed * dt;
        s.addScore(static_cast<uint32_t>(worldSpeed * dt * 0.4f) + 0);
        if (s.sectorDist >= s.sectorLength) {
            s.mode = GameMode::Landing;
            s.runwayX = 340.0f;
            s.touchedDown = false;
            s.addPopup(120, 48, "FINAL 34L", col::GoldBright);
        }

        // Spawn collectibles & chronometer rings
        s.spawnTimer -= dt;
        if (s.spawnTimer <= 0.0f) {
            s.spawnTimer = s.randRange(0.95f, 1.55f);
            const float roll = s.rand01();
            if (s.fuel < 48.0f && roll < 0.55f) {
                spawnEntity(s, EntityKind::FuelCell, 342.0f, s.randRange(42.0f, 152.0f),
                            -worldSpeed * 0.95f, 0.0f, 10);
            } else if (roll < 0.45f) {
                spawnEntity(s, EntityKind::CargoPod, 342.0f, s.randRange(38.0f, 150.0f),
                            -worldSpeed * 0.85f, 0.0f, 11);
            } else if (roll < 0.72f) {
                spawnEntity(s, EntityKind::ChronoRing, 346.0f, s.randRange(48.0f, 142.0f),
                            -worldSpeed * 1.0f, 0.0f, 16);
            } else {
                spawnEntity(s, EntityKind::FuelCell, 342.0f, s.randRange(44.0f, 152.0f),
                            -worldSpeed * 0.95f, 0.0f, 10);
            }
        }

        // Spawn hazards (scales smoothly with sector)
        s.hazardTimer -= dt;
        if (s.hazardTimer <= 0.0f) {
            const float minH = (1.15f - s.sector * 0.09f < 0.52f) ? 0.52f : (1.15f - s.sector * 0.09f);
            s.hazardTimer = s.randRange(minH, minH + 0.65f);
            const float roll = s.rand01();
            if (roll < 0.36f) {
                spawnEntity(s, EntityKind::StormCloud, 355.0f, s.randRange(38.0f, 134.0f),
                            -worldSpeed * 0.78f, 0.0f, 17);
            } else if (roll < 0.72f) {
                spawnEntity(s, EntityKind::BirdFlock, 344.0f, s.randRange(40.0f, 158.0f),
                            -worldSpeed * 1.18f, s.randRange(-8.0f, 8.0f), 11);
            } else {
                spawnEntity(s, EntityKind::RogueDrone, 346.0f, s.planeY + s.randRange(-26.0f, 26.0f),
                            -worldSpeed * 1.48f, 0.0f, 10);
            }
        }
    } else if (s.mode == GameMode::Landing) {
        // Scroll Runway 34L smoothly into place!
        s.runwayX -= worldSpeed * 0.85f * dt;
        if (s.runwayX <= 12.0f) {
            s.runwayX = 12.0f;
            // Smooth touchdown evaluation!
            const float vertErr = fabsf(s.planeVy);
            uint32_t bonus = 500;
            if (s.planeY >= 158.0f && vertErr < 28.0f) {
                std::snprintf(s.landingGrade, sizeof(s.landingGrade), "BUTTER!");
                bonus = 1200;
                s.touchdownQuality = 1.0f;
            } else if (s.planeY >= 140.0f && vertErr < 58.0f) {
                std::snprintf(s.landingGrade, sizeof(s.landingGrade), "SMOOTH!");
                bonus = 800;
                s.touchdownQuality = 0.75f;
            } else {
                std::snprintf(s.landingGrade, sizeof(s.landingGrade), "SAFE LDG");
                bonus = 450;
                s.touchdownQuality = 0.5f;
            }
            s.addScore(bonus);
            s.spawnBurst(s.planeX + 4, s.planeY + 8, col::GoldBright, 16, 85.0f, 2);
            s.spawnBurst(s.planeX + 4, s.planeY + 8, col::White, 10, 60.0f, 2);
            s.mode = GameMode::SectorClear;
            s.modeTimer = 0.0f;
            s.triggerSfx(GameState::SfxTouchdown);
        }
    }

    // Update entities & collisions
    for (int i = 0; i < kMaxEntities; ++i) {
        Entity& e = s.entities[i];
        if (!e.active) continue;

        e.phase += dt * 4.2f;
        e.x += e.vx * dt;
        e.y += e.vy * dt;

        if (e.kind == EntityKind::CargoPod) {
            e.y += sinf(e.phase * 0.8f) * 14.0f * dt;
        } else if (e.kind == EntityKind::BirdFlock) {
            e.y += sinf(e.phase * 1.1f) * 18.0f * dt;
        } else if (e.kind == EntityKind::RogueDrone) {
            // Subtle vertical homing when far away
            if (e.x > 160.0f) {
                const float dy = s.planeY - e.y;
                e.y += (dy > 0 ? 1.0f : -1.0f) * 18.0f * dt;
            }
        }

        if (e.x < -42.0f) {
            e.active = false;
            continue;
        }

        // Collision check against 747-8F hull centre
        const float dx = e.x - (s.planeX + 2.0f);
        const float dy = e.y - (s.planeY + 1.0f);
        const float dist = sqrtf(dx * dx + dy * dy);
        const float hitR = e.radius + 11.0f;

        if (dist < hitR) {
            switch (e.kind) {
                case EntityKind::CargoPod: {
                    e.active = false;
                    s.cargoDelivered++;
                    if (s.combo < 5) s.combo++;
                    s.comboTimer = 4.5f;
                    const uint32_t pts = 150u * s.combo;
                    s.addScore(pts);
                    s.flareCharge = (s.flareCharge + 18.0f > 100.0f) ? 100.0f : (s.flareCharge + 18.0f);
                    char buf[12];
                    std::snprintf(buf, sizeof(buf), "+%lu", static_cast<unsigned long>(pts));
                    s.addPopup(e.x - 8, e.y - 8, buf, col::GoldBright);
                    s.spawnBurst(e.x, e.y, col::GoldBright, 9, 65.0f, 2);
                    s.triggerSfx(GameState::SfxCargo, s.combo);
                    break;
                }
                case EntityKind::FuelCell: {
                    e.active = false;
                    s.fuel = (s.fuel + 30.0f > 100.0f) ? 100.0f : (s.fuel + 30.0f);
                    s.addScore(100);
                    s.addPopup(e.x - 10, e.y - 8, "FUEL+", col::FuelCyan);
                    s.spawnBurst(e.x, e.y, col::FuelCyan, 10, 62.0f, 2);
                    s.triggerSfx(GameState::SfxFuel);
                    break;
                }
                case EntityKind::ChronoRing: {
                    if (!e.scored && fabsf(dx) < 12.0f) {
                        e.scored = true;
                        s.addScore(400);
                        s.flareCharge = (s.flareCharge + 25.0f > 100.0f) ? 100.0f : (s.flareCharge + 25.0f);
                        s.addPopup(e.x - 12, e.y - 12, "SYNC +400", col::White);
                        s.spawnBurst(e.x, e.y, col::GoldBright, 12, 80.0f, 2);
                        s.triggerSfx(GameState::SfxRing);
                    }
                    break;
                }
                case EntityKind::StormCloud:
                    damagePlane(s, true);
                    e.active = false;
                    break;
                case EntityKind::BirdFlock:
                case EntityKind::RogueDrone:
                    damagePlane(s, false);
                    e.active = false;
                    break;
                default:
                    break;
            }
        }
    }

    // Particles
    for (int i = 0; i < kMaxParticles; ++i) {
        Particle& p = s.particles[i];
        if (!p.active) continue;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.vx *= (1.0f - 2.2f * dt);
        p.vy *= (1.0f - 2.2f * dt);
        p.life -= dt;
        if (p.life <= 0.0f) p.active = false;
    }

    // Floating score popups
    for (int i = 0; i < kMaxPopups; ++i) {
        Popup& pop = s.popups[i];
        if (!pop.active) continue;
        pop.y -= 26.0f * dt;
        pop.life -= dt * 1.15f;
        if (pop.life <= 0.0f) pop.active = false;
    }
}

} // namespace yssy
