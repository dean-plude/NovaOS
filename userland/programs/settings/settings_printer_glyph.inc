    case GL_PRINTER: {                          /* a printer: its body, the paper in and out */
        static const P in[] = { {28,40}, {28,12}, {72,12}, {72,40} };
        static const P body[] = { {12,40}, {88,40}, {88,74}, {12,74} };
        static const P out[] = { {28,62}, {72,62}, {72,90}, {28,90} };
        poly(in, 4, false, x, y, s, c); poly(body, 4, true, x, y, s, c); poly(out, 4, true, x, y, s, c);
        break; }
