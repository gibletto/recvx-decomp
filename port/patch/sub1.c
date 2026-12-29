@@drop Ps2ZbuffOffI Ps2DrawOTagI
@@re 1
(void KazuSet\(S_WORK\* st, unsigned char flg\)\r?\n\{\r?\n\s*PARTS\* pb, \*pb99;\r?\n\s*)unsigned int num1, num2;
==>
\1unsigned int num1 = 0, num2 = 0; /* not set for the box outside of its mode */
