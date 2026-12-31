/* The length of the first instructions of a compiled function; 0: not known, or it cannot be moved (tools/make_recomp.py check). */
static u32 X64Len(const u8 *p)
{
    u32 i = 0, op, imm = 0, m, mod, rm;
    int o16 = 0, w = 0;
    while (p[i] == 0x66 || p[i] == 0xF2 || p[i] == 0xF3) o16 |= p[i++] == 0x66;
    if ((p[i] & 0xF0) == 0x40) w = p[i++] >> 3 & 1;
    op = p[i++];
    if (op >= 0x50 && op <= 0x5F) return i;                         /* push, pop */
    if (op == 0x90) return i;
    if (op >= 0xB8 && op <= 0xBF) return i + (w ? 8 : o16 ? 2 : 4);  /* mov r, imm */
    if (op >= 0xB0 && op <= 0xB7) return i + 1;
    if (op == 0x0F) {
        op = p[i++];
        if (op == 0x38 || op == 0x3A) { if (op == 0x3A) imm = 1; i++; }
        else if ((op & 0xF0) == 0x80 || op == 0x05 || op == 0x0B || (op >= 0x30 && op <= 0x37)) return 0;
        else if (op == 0xC6 || op == 0xC2 || op == 0xBA || (op >= 0x70 && op <= 0x73) || op == 0xA4 || op == 0xAC) imm = 1;
        else if (op >= 0xC8 && op <= 0xCF) return i;                 /* bswap */
        else if (op == 0xA2 || op == 0x31 || op == 0x77) return i;
    } else if (op < 0x40) {
        if ((op & 7) == 4) return i + 1;
        if ((op & 7) == 5) return i + (o16 ? 2 : 4);
        if ((op & 7) > 5) return 0;
    } else if (op == 0x80 || op == 0x83 || op == 0x6B || op == 0xC0 || op == 0xC1 || op == 0xC6) imm = 1;
    else if (op == 0x81 || op == 0x69 || op == 0xC7) imm = o16 ? 2 : 4;
    else if (op == 0x98 || op == 0x99) return i;
    else if (op == 0xA8) return i + 1;
    else if (op == 0xA9) return i + (o16 ? 2 : 4);
    else if (op == 0xF6 || op == 0xF7) imm = (p[i] >> 3 & 7) < 2 ? op == 0xF6 ? 1 : o16 ? 2 : 4 : 0;
    else if (op == 0xFF) { if ((p[i] >> 3 & 7) > 1 && (p[i] >> 3 & 7) < 6) return 0; }
    else if (!((op >= 0x84 && op <= 0x8B) || op == 0x63 || op == 0x8D || (op >= 0xD0 && op <= 0xD3) || op == 0xFE)) return 0;
    m = p[i++], mod = m >> 6, rm = m & 7;
    if (mod != 3) {
        if (rm == 4) { if (mod == 0 && (p[i] & 7) == 5) i += 4; i++; }
        else if (mod == 0 && rm == 5) return 0;                      /* counts from its own place */
        if (mod == 1) i++;
        else if (mod == 2) i += 4;
    }
    return i + imm;
}
