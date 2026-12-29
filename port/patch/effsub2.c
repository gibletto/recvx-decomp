@@sub
        op = *opp++;
        
        num--;
        
        njPushMatrixEx();
        njPushMatrixEx();
        
        njUnitMatrix(NULL);
==>
        op = *opp++;
        
        num--;
        if (!op || !op->mtx) continue;                      /* the port: a flame that went out in this tick after it was listed */
        
        njPushMatrixEx();
        njPushMatrixEx();
        
        njUnitMatrix(NULL);
