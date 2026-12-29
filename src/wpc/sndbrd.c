#ifndef SNDBRD_RECURSIVE
#  define SNDBRD_RECURSIVE
#  include "driver.h"
#  include "core.h"
#  include "snd_cmd.h"
#  include "sndbrd.h"
#  include "wmssnd.h"
#  define SNDBRDINTF(name) extern const struct sndbrdIntf name##Intf;
#  include "sndbrd.c"
#  undef SNDBRDINTF
#  define SNDBRDINTF(name) &name##Intf,
   static const struct sndbrdIntf noSound = {0};
   static const struct sndbrdIntf *allsndboards[] = { &noSound,
#  include "sndbrd.c"
   NULL};
#if defined(PINMAME) && defined(LISY_SUPPORT)
#include "lisy/lisy.h"
#endif /* PINMAME && LISY_SUPPORT */

static struct intfData {
  const struct sndbrdIntf *brdIntf;
  WRITE_HANDLER((*data_cb));
  WRITE_HANDLER((*ctrl_cb));
  int type;
  int manCmdBuf; // if board requires 2 sound commands, keep last value here.
  WRITE_HANDLER((*manCmd)); // the main board's own sound commander handler for the board, see sndbrd_setManCmd
  int dataLog; // SNDBRD_DATALOG_*, see sndbrd_logData
  int dataLogged; // a data write was logged (SND_CMD_DATA): the game's sound commands come through sndbrd_data_w
  int inManCmd; // in sndbrd_manCmd's call of the board's manCmd_w
  int manCmdLogged; // ... and that logged the command already (through sndbrd_data_w)
  int volState, volByte, volSent; // where the data stream is in a master volume command, the game's volume byte and the one sent in its place (sndbrd_factory_volume_max)
} intf[2];

/* The interface that drives the board now: its own one, or with the sound off its
   soundOff stand-in (if any, else none). With the sound on it is always its own one. */
static const struct sndbrdIntf *sndbrd_intf(int board) {
  const struct sndbrdIntf *b = intf[board].brdIntf;
  if (b && !coreGlobals.soundEn && !(b->flags & SNDBRD_NOTSOUND))
    return (Machine->sample_rate == 0) ? b->soundOff : NULL;
  return b;
}

void sndbrd_init(int brdNo, int brdType, int cpuNo, UINT8 *romRegion,
                 WRITE_HANDLER((*data_cb)),WRITE_HANDLER((*ctrl_cb))) {
  const struct sndbrdIntf *b = allsndboards[brdType>>8];
  struct intfData *i = &intf[brdNo];
  struct sndbrdData brdData;
  i->dataLog = SNDBRD_DATALOG_ON;
  i->dataLogged = 0;
  i->inManCmd = 0;
  i->manCmd = NULL;
  i->volState = 0;
#if HAS_SAMPLES
  if ((brdType != SNDBRD_NONE) &&
      ((b->flags & SNDBRD_NOTSOUND) ||
       (Machine->drv->sound[0].sound_type && (Machine->drv->sound[0].sound_type != SOUND_SAMPLES))))
#else // HAS_SAMPLES
  if ((brdType != SNDBRD_NONE) &&
      ((b->flags & SNDBRD_NOTSOUND) || Machine->drv->sound[0].sound_type))
#endif // HAS_SAMPLES
  {
    brdData.boardNo = brdNo; brdData.subType = brdType & 0xff;
    brdData.cpuNo   = cpuNo; brdData.romRegion = romRegion;
    i->brdIntf = b;
    i->type    = brdType;
    i->data_cb = data_cb;
    i->ctrl_cb = ctrl_cb;
    i->manCmdBuf = -1;
    b = sndbrd_intf(brdNo);
    if (b && b->init)
      b->init(&brdData);
  }

  reinit_pinSound();
}

int sndbrd_exists(int board) {
  return (intf[board].brdIntf &&
          ((intf[board].brdIntf->flags & SNDBRD_NOTSOUND) == 0));
}
const char* sndbrd_typestr(int board) {
  return intf[board].brdIntf ? intf[board].brdIntf->typestr : NULL;
}

void sndbrd_exit(int board) {
  const struct sndbrdIntf *b = sndbrd_intf(board);
  if (b && b->exit)
    b->exit(board);
  memset(&intf[board],0,sizeof(intf[0]));
}
void sndbrd_diag(int board, int button) {
  const struct sndbrdIntf *b = sndbrd_intf(board);
  if (b && b->diag)
    b->diag(button);
}

/*-- pmoptions.factory_volume_max --
  A board with a master volume of its own applies it before its 16-bit output (the ADSP
  program of a DCS board, the BSMT2000 of a Whitestar board), so a quiet setting leaves
  that output few of its 16 bits. Apollo 13 at its factory volume (level 3 of 31) peaks at
  about 150 of 32768, and what the cut to 16 bits drops is 35 dB under the sound; at
  level 30 it is 68 dB under it (counted in bsmt2000.c's high level emulation, on its
  sounds 1E and 01). A host that turns the sound up afterwards turns that up too.
  With the option, the master volume the game sends is replaced on its way to the board
  by the loudest one at which the family's sounds do not clip, apart from single clicks
  (measured with rom2altsound: afm_113b, cv_20h and mm_109c, swep1_130, apollo13 and
  xfiles), and the host is expected to set the level itself (VPX's Loudness does). The game's volume
  setting then no longer changes the level; a volume of 0 still mutes. The sound command
  log (AltSound, plugins) gets the game's own bytes, and what the sound commander sends
  (sndbrd_manCmd) is left alone.
  - DCS: 55 AA vv ~vv (vv = level * 8 + 7), vv becomes EF (level 29 of 31). The bytes are
    matched where they come, without the board's pairing into words: a sound whose
    number ends in 55 (afm_113b has 0155, 0355 and 0455) followed by a word AAxx would be
    taken for it, but the sound numbers stay far below AA00 (afm_113b: 0001 to 0469). A
    4th byte that is not the 3rd one's complement is left as it is, and the board drops
    the command as it would have dropped the game's.
  - Whitestar: FE xx (xx = 10, the loudest, to 2F, silent), which FD completes: xx becomes
    11 (level 30 of 31).
  - Pinball 2000 sends 16-bit words, not through here: see dcs_p2k_data_w (wmssnd.c).
  Left alone: the boards whose volume is the mixer's own level (WPCS), which lose nothing,
  the Data East boards (a pot on the board), and the Whitestar boards with an AT91
  (SNDBRD_DE3S), which take the same FE xx but were not looked at.
  The option is read when the game starts. A host that stops setting the level during the
  game pauses it (sndbrd_factory_volume_max_pause): the game's volume commands then go
  through as they are, and are still followed, so the game's own volume is back.
  A pause, or its end, reaches the board with the game's next volume command. A Whitestar
  game keeps sending its own (every 0.5 s: apollo13 and xfiles, in attract mode). A DCS
  or Pinball 2000 game sends one at boot and when its volume setting changes: until the
  next one, the board keeps the volume it has and its output is scaled by what separates
  it from the volume it should have (dcs_masterVolume, wmssnd.c), which the board's volume
  law gives. */
static volatile int fvmPaused;

void sndbrd_factory_volume_max_pause(int paused) { fvmPaused = paused ? 1 : 0; }
int sndbrd_factory_volume_max_paused(void) { return fvmPaused; }

/* Whether the option is set and the running game has a sound board it acts on */
int sndbrd_factory_volume_max_applies(void) {
  int board;
  if (!pmoptions.factory_volume_max) return 0;
  for (board = 0; board < 2; board++) {
    if (!intf[board].brdIntf) continue;
    switch (intf[board].type) {
      case SNDBRD_DCS: case SNDBRD_DCSB: case SNDBRD_DCS95: case SNDBRD_DCSP2K:
        return 1;
      case SNDBRD_DE2S:
        if (core_gameData->gen & GEN_ALLWS) return 1;
        break;
    }
  }
  return 0;
}

static int sndbrd_factory_volume_max(int board, int data) {
  struct intfData *i = &intf[board];
  const int byte = data & 0xff;
  switch (i->type) {
    case SNDBRD_DCS: case SNDBRD_DCSB: case SNDBRD_DCS95:
      switch (i->volState) {
        case 2: // the volume byte
          i->volState = 3; i->volByte = byte;
          i->volSent = (byte > 0x07 && !fvmPaused) ? 0xef : byte;
          return (i->volSent == byte) ? data : i->volSent;
        case 3: // its complement
          i->volState = 0;
          if (byte != (~i->volByte & 0xff)) return data; // no master volume after all
          if (i->volByte <= 0x07) { dcs_masterVolume(-1, -1, 0); return data; } // mute
          dcs_masterVolume(i->volByte, i->volSent, 0xef);
          return (i->volSent == i->volByte) ? data : (~i->volSent & 0xff);
        case 1:
          if (byte == 0xaa) { i->volState = 2; break; }
          /* fall through */
        default:
          i->volState = (byte == 0x55);
      }
      break;
    case SNDBRD_DE2S:
      if (core_gameData->gen & GEN_ALLWS) {
        const int isVolume = i->volState && byte >= 0x10 && byte <= 0x2e;
        i->volState = (byte == 0xfe);
        if (isVolume && !fvmPaused) return 0x11;
      }
      break;
  }
  return data;
}

void sndbrd_data_w(int board, int data) {
  const struct sndbrdIntf *b = intf[board].brdIntf;
  if(b && (b->flags & SNDBRD_NOTSOUND)==0) {
    if (intf[board].dataLog == SNDBRD_DATALOG_ON) {
      snd_cmd_log_src(board, data, SND_CMD_DATA);
      if (intf[board].inManCmd)
        intf[board].manCmdLogged = 1;
      else
        intf[board].dataLogged = 1;
    }
    else if (intf[board].dataLog == SNDBRD_DATALOG_LEGACY) // for the old AltSound packs only
      snd_cmd_log_src(board, data, SND_CMD_LEGACY);
#if defined(LISY_SUPPORT)
    lisy_sound_handler( board, data ); // LISY still gets every write, as before sndbrd_logData
#endif
  }
  b = sndbrd_intf(board);
  if (b && b->data_w) {
#if 0
    if((b->flags & SNDBRD_NOTSOUND)==0)
      snd_cmd_log(board, data);
#endif
    if (pmoptions.factory_volume_max && b == intf[board].brdIntf)
      data = sndbrd_factory_volume_max(board, data);
    if (b->flags & SNDBRD_NODATASYNC)
      b->data_w(board, data);
    else
    {
      sndbrd_sync_w(b->data_w, board, data);
      //snd_cmd_log(board, data);
    }
  }
}
int sndbrd_data_r(int board) {
  const struct sndbrdIntf *b = sndbrd_intf(board);
  if (b && b->data_r)
    return b->data_r(board);
  return 0;
}
void sndbrd_ctrl_w(int board, int data) {
  const struct sndbrdIntf *b = sndbrd_intf(board);
  if (b && b->ctrl_w) {
    if (b->flags & SNDBRD_NOCTRLSYNC)
      b->ctrl_w(board, data);
    else
      sndbrd_sync_w(b->ctrl_w, board, data);
  }
}
int sndbrd_ctrl_r(int board) {
  const struct sndbrdIntf *b = sndbrd_intf(board);
  if (b && b->ctrl_r)
    return b->ctrl_r(board);
  return 0;
}
void sndbrd_ctrl_cb(int board, int data) {
  if (intf[board].ctrl_cb) {
    if (intf[board].brdIntf && (intf[board].brdIntf->flags & SNDBRD_NOCBSYNC))
      intf[board].ctrl_cb(board, data);
    else
      sndbrd_sync_w(intf[board].ctrl_cb, board, data);
  }
}
void sndbrd_data_cb(int board, int data) {
  if (intf[board].data_cb) {
    if (intf[board].brdIntf && (intf[board].brdIntf->flags & SNDBRD_NOCBSYNC))
      intf[board].data_cb(board, data);
    else
      sndbrd_sync_w(intf[board].data_cb, board, data);
  }
}
void sndbrd_manCmd(int board, int cmd) {
  const struct sndbrdIntf *b;
  if (board < 0 || board >= (int)(sizeof(intf) / sizeof(intf[0])))
    return;
  b = sndbrd_intf(board);
  if (b && (b->manCmd_w || (b == intf[board].brdIntf && intf[board].manCmd))) {
    struct intfData *i = &intf[board];
    const mem_write_handler manCmd_w = (b == i->brdIntf && i->manCmd) ? i->manCmd : b->manCmd_w;
    if ((b->flags & SNDBRD_DOUBLECMD) && (i->manCmdBuf < 0))
      { i->manCmdBuf = cmd; return; }
    i->inManCmd = 1; i->manCmdLogged = 0;
    manCmd_w(i->manCmdBuf, cmd);
    i->inManCmd = 0;
    /* The commander's command is what the game writes to the board: log it as such (AltSound, libpinmame,
       PinSound; not the commander's own log), unless manCmd_w did already (via sndbrd_data_w, e.g. Alvin G.).
       Only where the game's commands come through sndbrd_data_w: where the driver logs them itself, its
       commander path does so if it can (e.g. Mr. Game, Capcom). -1 (no byte) ends a 2 board command with an
       odd byte count, a byte held back for a SNDBRD_DOUBLECMD board is still sent then */
    if (!i->manCmdLogged && i->dataLog == SNDBRD_DATALOG_ON && i->dataLogged) {
      if (i->manCmdBuf >= 0)
        snd_cmd_log_src(board, i->manCmdBuf, SND_CMD_DATA);
      if (cmd >= 0)
        snd_cmd_log_src(board, cmd, SND_CMD_DATA);
    }
    i->manCmdBuf = -1;
  }
}
/* By default every data write is logged as a sound command (SNDBRD_DATALOG_ON). A main board whose
   data lines are not only used for sound commands logs the commands itself and turns this off
   (SNDBRD_DATALOG_OFF, or SNDBRD_DATALOG_LEGACY if AltSound packs were made from the data writes). */
void sndbrd_logData(int board, int mode) {
  intf[board].dataLog = mode;
}
int sndbrd_getLogData(int board) {
  return (board >= 0 && board < (int)(sizeof(intf) / sizeof(intf[0]))) ? intf[board].dataLog : SNDBRD_DATALOG_ON;
}
/* The main board handles the commander's commands for the board itself. For this game only: sndbrd_init
   resets it (the board interface is shared by all games) */
void sndbrd_setManCmd(int board, WRITE_HANDLER((*manCmd))) {
  intf[board].manCmd = manCmd;
}
void sndbrd_0_init(int brdType, int cpuNo, UINT8 *romRegion,
                   WRITE_HANDLER((*data_cb)),WRITE_HANDLER((*ctrl_cb))) {
  sndbrd_init(0, brdType, cpuNo, romRegion, data_cb, ctrl_cb);
}
void sndbrd_1_init(int brdType, int cpuNo, UINT8 *romRegion,
                   WRITE_HANDLER((*data_cb)),WRITE_HANDLER((*ctrl_cb))) {
  sndbrd_init(1, brdType, cpuNo, romRegion, data_cb, ctrl_cb);
}
void sndbrd_0_exit(void) { sndbrd_exit(0); }
void sndbrd_1_exit(void) { sndbrd_exit(1); }
void sndbrd_0_diag(int button) { sndbrd_diag(0,button); }
void sndbrd_1_diag(int button) { sndbrd_diag(1,button); }
WRITE_HANDLER(sndbrd_0_data_w) { sndbrd_data_w(0,data); }
WRITE_HANDLER(sndbrd_1_data_w) { sndbrd_data_w(1,data); }
WRITE_HANDLER(sndbrd_0_ctrl_w) { sndbrd_ctrl_w(0,data); }
WRITE_HANDLER(sndbrd_1_ctrl_w) { sndbrd_ctrl_w(1,data); }
 READ_HANDLER(sndbrd_0_data_r) { return sndbrd_data_r(0); }
 READ_HANDLER(sndbrd_1_data_r) { return sndbrd_data_r(1); }
 READ_HANDLER(sndbrd_0_ctrl_r) { return sndbrd_ctrl_r(0); }
 READ_HANDLER(sndbrd_1_ctrl_r) { return sndbrd_ctrl_r(1); }
int sndbrd_type(int offset) { return intf[offset].type; }
int sndbrd_0_type()         { return intf[0].type; }
int sndbrd_1_type()         { return intf[1].type; }

#define MAX_SYNCS 5
static struct {
  int used;
  WRITE_HANDLER((*handler));
  int offset,data;
} syncData[MAX_SYNCS];

static void sndbrd_doSync(int param) {
  syncData[param].used = FALSE;
  syncData[param].handler(syncData[param].offset,syncData[param].data);
}

void sndbrd_sync_w(WRITE_HANDLER((*handler)),int offset, int data) {
  int ii;

  if (!handler) return;
  for (ii = 0; ii < MAX_SYNCS; ii++)
    if (!syncData[ii].used) {
      syncData[ii].used = TRUE;
      syncData[ii].handler = handler;
      syncData[ii].offset = offset;
      syncData[ii].data = data;
      timer_set(TIME_NOW, ii, sndbrd_doSync);
      return;
    }
  DBGLOG(("Warning: out of sync timers"));
}
const struct sndbrdIntf NULLIntf = { 0 }; // remove when all boards below works.
#else /* SNDBRD_RECURSIVE */
/* Sound board drivers */
  SNDBRDINTF(s11cs)
  SNDBRDINTF(wpcs)
  SNDBRDINTF(dcs)
  SNDBRDINTF(by32)
  SNDBRDINTF(by51)
  SNDBRDINTF(s11js)
  SNDBRDINTF(by61)
  SNDBRDINTF(by45)
  SNDBRDINTF(byTCS)
  SNDBRDINTF(bySD)
  SNDBRDINTF(s67s)
  SNDBRDINTF(s11s)
  SNDBRDINTF(de2s)
  SNDBRDINTF(de1s)
  SNDBRDINTF(dedmd16)
  SNDBRDINTF(dedmd32)
  SNDBRDINTF(dedmd64)
  SNDBRDINTF(gts80s)
  SNDBRDINTF(gts80ss)
  SNDBRDINTF(gts80b)
  SNDBRDINTF(hankin)
  SNDBRDINTF(atari1s)
  SNDBRDINTF(atari2s)
  SNDBRDINTF(taito)
  SNDBRDINTF(zac1311)
  SNDBRDINTF(zac1125)
  SNDBRDINTF(zac1346)
  SNDBRDINTF(zac1370)
  SNDBRDINTF(techno)
  SNDBRDINTF(st100)
  SNDBRDINTF(st300)
  SNDBRDINTF(astro)
  SNDBRDINTF(gpSSU1)
  SNDBRDINTF(gpSSU2)
  SNDBRDINTF(gpSSU4)
  SNDBRDINTF(gpMSU1)
  SNDBRDINTF(gpMSU3)
  SNDBRDINTF(alvgs1)
  SNDBRDINTF(alvgs2)
  SNDBRDINTF(alvgdmd)
  SNDBRDINTF(capcoms)
  SNDBRDINTF(spinb)
  SNDBRDINTF(mrgame)
  SNDBRDINTF(de3s)
  SNDBRDINTF(rowamet)
  SNDBRDINTF(nuova)
  SNDBRDINTF(grand)
  SNDBRDINTF(jvh)
  SNDBRDINTF(tabart)
  SNDBRDINTF(jeutel)
  SNDBRDINTF(play1s)
  SNDBRDINTF(play2s)
  SNDBRDINTF(play3s)
  SNDBRDINTF(play4s)
  SNDBRDINTF(zsu)
  SNDBRDINTF(playzs)
  SNDBRDINTF(tecnoplay)
  SNDBRDINTF(joctronic)
  SNDBRDINTF(barni)
#endif /* SNDBRD_RECURSIVE */
