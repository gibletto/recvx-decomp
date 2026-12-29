@@sub
memcpy(Room_SoundEnv,
==>
memcpy(&Room_SoundEnv,
@@re 1
(int MountSoundAfs\(\)\r?\n\{\r?\n    int i; *\r?\n    int WorkSize; *\r?\n    unsigned char\* p; *\r?\n)
==>
\1
    static int own;                 /* the names below are changed in place, and are constants */
    if (!own) for (own = 1, i = 0; SoundAfsPatDef[i].AfsFileName != NULL; i++) SoundAfsPatDef[i].AfsFileName = strdup(SoundAfsPatDef[i].AfsFileName);
@@sub
char ThreeDVolTbl[510]
==>
char ThreeDVolTbl[512]
@@sub
char PanTbl360[68]
==>
char PanTbl360[72]
@@sub
char PanTbl360Vol[68]
==>
char PanTbl360Vol[72]
@@sub
Val > sizeof(ThreeDVolTbl)
==>
Val > 510
