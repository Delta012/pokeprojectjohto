    .include "macros/btlcmd.inc"

    .data

_000:
    // {0} is paralyzed! It can’t move!
    PrintMessageAndPlayBattleAnimation msg_0197_00130, TAG_NICKNAME, BATTLER_CATEGORY_ATTACKER, BATTLER_CATEGORY_ATTACKER, BATTLE_ANIMATION_PARALYZED
    Wait 
    WaitButtonABTime 30
    UnlockMoveChoice BATTLER_CATEGORY_ATTACKER
    End 
