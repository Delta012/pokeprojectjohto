    .include "macros/btlcmd.inc"

    .data

_000:
    // {0} is frozen solid!
    PrintMessageAndPlayBattleAnimation msg_0197_00111, TAG_NICKNAME, BATTLER_CATEGORY_ATTACKER, BATTLER_CATEGORY_ATTACKER, BATTLE_ANIMATION_FROZEN
    Wait 
    WaitButtonABTime 30
    End 
