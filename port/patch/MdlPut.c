@@top
extern void cvx_mid_seen(void *), cvx_mid_calc(void *);
@@sub
    mlwP = ewP->mlwP;
    owP = mlwP->owP;
    
    if (mlwP->texP != NULL) 
==>
    cvx_mid_seen(ewP);
    mlwP = ewP->mlwP;
    owP = mlwP->owP;
    
    if (mlwP->texP != NULL) 
@@sub
    bhCalcTree(ewP->mtx, ewP->mlwP);
==>
    bhCalcTree(ewP->mtx, ewP->mlwP);
    cvx_mid_calc(ewP);
