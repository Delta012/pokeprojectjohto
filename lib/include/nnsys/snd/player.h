#ifndef GUARD_PLAYER_H
#define GUARD_PLAYER_H

typedef struct NNSSndHandle {
    struct NNSSndSeqPlayer *player;
} NNSSndHandle;

// per-group dB offset added at every playing sequence's volume combine
// (pokeprojectjohto; see lib/NitroSystem/src/snd_player.c)
#define NNS_SND_GROUP_MUSIC 0
#define NNS_SND_GROUP_SOUND 1
#define NNS_SND_GROUP_CRY   2
#define NNS_SND_GROUP_STEP  3 // footsteps and wall bumps (pokeprojectjohto)

void NNS_SndHandleInit(NNSSndHandle *handle);
void NNS_SndHandleReleaseSeq(NNSSndHandle *handle);
void NNS_SndPlayerStopSeqByPlayerNo(int playerNo, int fadeFrame);
void NNS_SndPlayerSetAllocatableChannel(int playerNo, u32 chBitFlag);
void NNS_SndPlayerSetPlayableSeqCount(int playerNo, int seqCount);
BOOL NNS_SndPlayerCreateHeap(int playerNo, NNSSndHeapHandle heap, u32 size);
void NNS_SndPlayerPauseByPlayerNo(int playerNo, BOOL flag);
int NNS_SndPlayerCountPlayingSeqByPlayerNo(int playerNo);
void NNS_SndPlayerSetPlayerVolume(int playerNo, u8 volume);
void NNS_SndSetGroupVolumeOffset(int group, s16 decibels);

#endif // GUARD_PLAYER_H
