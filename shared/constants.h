#pragma once

namespace chrono_rift {

const char* const kSharedMemoryName = "/chrono_rift_shared_state";
const unsigned int kSharedMemoryVersion = 1;

const int kMaxPlayers = 4;
const int kMinEnemies = 2;
const int kMaxEnemies = 9;
const int kMaxEntities = kMaxPlayers + kMaxEnemies;
const int kInventorySlots = 20;
const int kStorageCapacity = 16;
const int kArtifactCount = 3;
const int kActionLogLines = 24;
const int kActionLogWidth = 128;
const int kMaxThreadsPerProcess = kMaxEnemies;

const int kPlayerMaxStamina = 100;
const int kEnemyMaxStamina = 150;
const int kSkipStaminaPercent = 50;
const int kWinKillTarget = 10;
const int kStunSeconds = 3;
const int kUltimatePauseSeconds = 10;
const int kNpcTurnTimeoutSeconds = 3;
const int kPlayerTurnTimeoutSeconds = 30;
const int kNpcAttackWindupSeconds = 1;
const int kHitEffectVisibleMs = 850;
const int kUiBannerVisibleMs = 1200;
const int kScreenWidth = 1440;
const int kScreenHeight = 900;
const int kActionLogCapacity = 6;
const int kSpriteLabelWidth = 48;
const int kMaxPendingDrops = 4;
const int kDropVisibleMs = 30000;
const int kDroppableWeaponStart = 2;
const int kDroppableWeaponCount = 6;

const char* const kArtifactNames[kArtifactCount] = {
    "Solar Core",
    "Lunar Blade",
    "Eclipse Relic",
};

const int kUiEventNone = 0;
const int kUiEventAttack = 1;
const int kUiEventDefeat = 2;
const int kUiEventStunned = 3;
const int kUiEventUltimate = 4;
const int kUiEventHeal = 5;
const int kUiEventVictory = 6;

}
