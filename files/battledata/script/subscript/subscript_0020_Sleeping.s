    .include "macros/btlcmd.inc"

    .data

_000:
    // {0} is fast asleep.
    PrintMessageAndPlayBattleAnimation msg_0197_00299, TAG_NICKNAME, BATTLER_CATEGORY_ATTACKER, BATTLER_CATEGORY_ATTACKER, BATTLE_ANIMATION_ASLEEP
    Wait 
    WaitButtonABTime 30
    End 
