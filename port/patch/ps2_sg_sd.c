@@drop CpSifDmaTransEEToIOP CpEEWait
@@func sdDrvInit
SDE_ERR	sdDrvInit( SDMEMBLK handle)
{
    SdrInit();
    RoomFxLevel = 0; FxLevelTimer = 0; CurrentFxLevel = 0; AddFxLevel = 0;
    SdrSetRev(0, 5, 0, 0, 0); SdrSetRev(1, 5, CurrentFxLevel, 0, 0);
    return SDE_ERR_NOTHING;
}
@@re 1
(set_snd_work->vol = set_snd_work->vol_old \+ [^;]*;)
==>
\1 dvol = set_snd_work->vol; /* the original returned whatever was in the register */
