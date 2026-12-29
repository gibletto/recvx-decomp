@@sub
static EN05_WE_WORK WE_02[4] =
==>
static EN05_WE_WORK WE_02[5] =
@@sub
    {17, -2.0f, 3.0f, 1}
==>
    {17, -2.0f, 3.0f, 1}, {0, 0.0f, 0.0f, 2}   /* read past the end; the console has the next table there */
@@sub
                if (dist > 0.0f)
                {
                    rate = 10.0f / dist;
==>
                rate = 1.0f;                            /* on the spot: as close by */
                if (dist > 0.0f)
                {
                    rate = 10.0f / dist;
