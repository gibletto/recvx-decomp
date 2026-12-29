@@re 1
(            sys->stg_no = 5;\r?\n[^}]*sys->ply_id = 3;\s*\}\r?\n)
==>
\1
        {   /* tests: CVX_ROOM=stage,room,case,player starts there, CVX_POS=n at its entrance n */
            const char *e = getenv("CVX_ROOM"); int a = 0, b = 0, c = 0, d = 0;
            extern void host_mark_game(void); host_mark_game();
            if (e && sscanf(e, "%d,%d,%d,%d", &a, &b, &c, &d) >= 2) { sys->stg_no = a; sys->rom_no = b; sys->rcase = c; sys->ply_id = d; }
            if (getenv("CVX_POS")) sys->pos_no = atoi(getenv("CVX_POS"));
        }
