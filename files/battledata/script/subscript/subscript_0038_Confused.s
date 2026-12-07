    .include "macros/btlcmd.inc"

    .data

_000:
    // {0} is confused!
    PrintMessageAndPlayBattleAnimation msg_0197_00150, TAG_NICKNAME, BATTLER_CATEGORY_ATTACKER, BATTLER_CATEGORY_ATTACKER, BATTLE_ANIMATION_CONFUSED
    Wait 
    WaitButtonABTime 30
    End 
