@@top
extern int cvx_mid_mute;
@@sub
    if (SeInfo[pRequestInfo->SlotNo].Flag != 0) 
    {
        switch (pRequestInfo->PanDelayTime) 
==>
    if (SeInfo[pRequestInfo->SlotNo].Flag != 0 && !cvx_mid_mute) 
    {
        switch (pRequestInfo->PanDelayTime) 
