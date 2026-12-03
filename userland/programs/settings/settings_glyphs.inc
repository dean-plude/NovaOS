/* Desktop outline glyphs used by File Explorer. */
    case GL_SHIELD: {
        static const P shield[] = { {50,6}, {88,20}, {84,58}, {50,94}, {16,58}, {12,20} };
        poly(shield, 6, true, x, y, s, c);
        break; }
    case GL_PC: {
        static const P scr[] = { {12,20}, {88,20}, {88,66}, {12,66} };
        static const P stand[] = { {50,66}, {50,80} }, base[] = { {32,82}, {68,82} };
        poly(scr, 4, true, x, y, s, c); poly(stand, 2, false, x, y, s, c); poly(base, 2, false, x, y, s, c);
        break; }
    case GL_DOCUMENTS: case GL_FILE: {
        static const P l1[] = { {40,52}, {60,52} }, l2[] = { {40,66}, {60,66} };
        poly(G_PAGE, 5, true, x, y, s, c); poly(G_FOLD, 3, false, x, y, s, c);
        if (g == GL_DOCUMENTS) { poly(l1, 2, false, x, y, s, c); poly(l2, 2, false, x, y, s, c); }
        break; }
    case GL_DOWNLOADS: {
        static const P shaft[] = { {50,16}, {50,62} }, head[] = { {32,46}, {50,64}, {68,46} };
        static const P tray[] = { {20,82}, {80,82} };
        poly(shaft, 2, false, x, y, s, c); poly(head, 3, false, x, y, s, c); poly(tray, 2, false, x, y, s, c);
        break; }
    case GL_PICTURES: {
        static const P fr[] = { {14,22}, {86,22}, {86,78}, {14,78} };
        static const P mt[] = { {20,72}, {40,50}, {54,64}, {64,55}, {80,72} };
        poly(fr, 4, true, x, y, s, c); poly(mt, 5, false, x, y, s, c);
        ring(x, y, s, 66, 38, 6, 6, c);
        break; }
    case GL_PERSON: {
        static const P sh[] = { {20,84}, {26,68}, {38,60}, {62,60}, {74,68}, {80,84} };
        ring(x, y, s, 50, 34, 14, 14, c); poly(sh, 6, false, x, y, s, c);
        break; }
    case GL_CODE: {
        static const P l[] = { {36,28}, {16,50}, {36,72} }, r[] = { {64,28}, {84,50}, {64,72} };
        static const P sl[] = { {56,22}, {44,78} };
        poly(l, 3, false, x, y, s, c); poly(r, 3, false, x, y, s, c); poly(sl, 2, false, x, y, s, c);
        break; }
    case GL_WINDOWS:
        GlyphDrawWindow(x, y, s, c);
        break;
    case GL_FOLDER:
        poly(G_FOLDER, 6, true, x, y, s, c);
        break;
    case GL_PLUS: {
        static const P v[] = { {50,20}, {50,80} }, h[] = { {20,50}, {80,50} };
        poly(v, 2, false, x, y, s, c); poly(h, 2, false, x, y, s, c);
        break; }
    case GL_SEARCH: {
        static const P hd[] = { {62,62}, {84,84} };
        ring(x, y, s, 44, 44, 26, 26, c); poly(hd, 2, false, x, y, s, c);
        break; }
    case GL_NETWORK: case GL_NETWORK_OFF:
        GlyphDrawNetwork(g == GL_NETWORK, x, y, s, c);
        break;
    case GL_CHEVRON: {
        static const P v[] = { {40,24}, {64,50}, {40,76} };
        poly(v, 3, false, x, y, s, c);
        break; }
    case GL_BACK: {
        static const P sh[] = { {80,50}, {22,50} }, hd[] = { {44,28}, {22,50}, {44,72} };
        poly(sh, 2, false, x, y, s, c); poly(hd, 3, false, x, y, s, c);
        break; }
    case GL_UP: {
        static const P sh[] = { {50,80}, {50,22} }, hd[] = { {28,44}, {50,22}, {72,44} };
        poly(sh, 2, false, x, y, s, c); poly(hd, 3, false, x, y, s, c);
        break; }
