#include "errno.h"
#include "libc.h"

enum OperandType { OP_NONE = 0, OP_IMM, OP_REG, OP_PC, OP_SP, OP_MEM, OP_LABEL, OP_UNRECOGNIZED };

struct Operand {
        enum OperandType type;

        union {
                uint8_t reg;
                uint32_t num;
                uint32_t addr;
        };
};

enum ConditionCode {
        EQ = 0x0,
        NE = 0x1,
        CS = 0x2,
        CC = 0x3,
        MI = 0x4,
        PL = 0x5,
        VS = 0x6,
        VC = 0x7,
        HI = 0x8,
        LS = 0x9,
        GE = 0xA,
        LT = 0xB,
        GT = 0xC,
        LE = 0xD,
        AL = 0xE,
        NV = 0xF
};

enum SizeQualifier { NARROW = 0, WIDE };

struct Instruction {
        char mnemonic[10];

        uint32_t opcode;
        bool conditional;
        enum ConditionCode cc;
        enum SizeQualifier q;
        bool s;
        bool write_back;
        bool ns;

        enum OperandType operand_types[3];

        int (*encoder)(struct Instruction *instr, struct Operand operands[3]);

        uint32_t encoding;
        uint8_t size;
};

struct Label {
        char name[32];
        uint32_t address;
};

uint32_t address = 0;
struct Label *labels = nullptr;
int labels_count = 0;
int labels_len = 0;

bool ends_with(const char *src, const char *s) {
        int srclen = strlen(src);
        int slen = strlen(s);
        if (slen > srclen) {
                return false;
        }

        int idx = srclen - slen;
        for (int i = 0; i < slen; ++i) {
                if (src[idx + i] != s[i]) {
                        return false;
                }
        }

        return true;
}


//--------------------------------
// Instruction Encodings
//--------------------------------


int encode16_imm8(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;
        instr->encoding |= (0xff & operands[0].num);

        return 0;
}

int encode16_branch_cond_imm8(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;
        instr->encoding |= instr->cc << 8;

        if (operands[0].type == OP_IMM) {
                instr->encoding |= (0xff & operands[0].num);
        }
        else if (operands[0].type == OP_LABEL) {
                int32_t pc = (int32_t) (address + 4);
                int32_t off = (int32_t) operands[0].addr - pc;
                int32_t ext = off >> 1;
                instr->encoding |= (0xff & ext);
        }

        return 0;
}

int encode16_branch_imm11(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;

        if (operands[0].type == OP_IMM) {
                instr->encoding |= (0x7ff & operands[0].num);
        }
        else if (operands[0].type == OP_LABEL) {
                int32_t pc = (int32_t) (address + 4);
                int32_t off = (int32_t) operands[0].addr - pc;
                int32_t ext = off >> 1;
                instr->encoding |= (0x7ff & ext);
        }

        return 0;
}

int encode16_branch_reg(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;

        instr->encoding |= instr->ns << 2;
        instr->encoding |= (operands[0].reg & 0xf) << 3;

        return 0;
}

int encode32_branch_imm10_imm11(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;

        int32_t pc = (int32_t) (address + 4);
        int32_t off = ((int32_t) operands[0].addr) - pc;

        int s = off < 0 ? 1 : 0;
        int i1 = (off >> 23) & 1;
        int i2 = (off >> 22) & 1;
        int j1 = (~(i1 ^ s)) & 1;
        int j2 = (~(i2 ^ s)) & 1;
        uint16_t imm10 = (off >> 12) & 0x3ff;
        uint16_t imm11 = (off >> 1) & 0x7ff;

        instr->encoding |= s << 26;
        instr->encoding |= imm10 << 16;
        instr->encoding |= j1 << 13;
        instr->encoding |= j2 << 11;
        instr->encoding |= imm11;

        return 0;
}

int encode16_reg_reg(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;

        bool rd_high = operands[0].reg > 7 ? true : false;
        instr->encoding |= rd_high << 7;

        instr->encoding |= (0xf & operands[1].reg) << 3;
        instr->encoding |= (0x7 & operands[0].reg);

        return 0;
}

int encode16_low_imm8(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;
        instr->encoding |= (0x700 & (operands[0].reg << 8));

        if (operands[1].type == OP_IMM) {
                instr->encoding |= (0xff & operands[1].num);
        }
        else if (operands[1].type == OP_LABEL) {
                int32_t pc = ((int32_t) (address + 4)) &
                             ~3u; // this alignment is for ADR instructions, do other instructions use it?
                int32_t off = (int32_t) operands[1].addr - pc;
                int32_t ext = off >> 2;
                instr->encoding |= (0xff & ext);
        }

        return 0;
}

int encode16_low_low_imm3(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;
        instr->encoding |= (operands[2].reg & 7) << 6;
        instr->encoding |= (operands[1].reg & 7) << 3;
        instr->encoding |= (operands[0].reg & 7);

        return 0;
}

int encode16_low_low_imm5(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;
        instr->encoding |= (operands[2].reg & 0x1f) << 6;
        instr->encoding |= (operands[1].reg & 7) << 3;
        instr->encoding |= (operands[0].reg & 7);

        return 0;
}

int encode16_low_low_low(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;
        instr->encoding |= (operands[2].reg & 7) << 6;
        instr->encoding |= (operands[1].reg & 7) << 3;
        instr->encoding |= (operands[0].reg & 7);

        return 0;
}

int encode16_cmp_reg_reg(struct Instruction *instr, struct Operand operands[3]) {
        instr->encoding = instr->opcode;

        if (operands[0].reg <= 7 && operands[1].reg <= 7) {
                instr->encoding |= 0x0280;
                instr->encoding |= (operands[1].num & 7) << 3;
                instr->encoding |= (operands[0].reg & 7);
                return 0;
        }

        instr->encoding |= 0x0500;
        if (operands[0].reg >= 7) {
                instr->encoding |= (1 << 7);
        }
        instr->encoding |= (operands[1].reg & 0xf) << 3;
        instr->encoding |= (operands[0].reg & 7);


        return 0;
}

struct Instruction instr_lookup[] = {
        /* ===========================
         * MOV
         * =========================== */
        {
                // movs Rd, #imm8
                .mnemonic = "movs",
                .opcode = 0x2000,
                .operand_types = {OP_REG, OP_IMM},
                .encoder = encode16_low_imm8,
                .size = 2,
        },
        {
                // mov Rd, Rm;          D = Destination Register High bit
                .mnemonic = "mov",
                .opcode = 0x4600,
                .operand_types = {OP_REG, OP_REG},
                .encoder = encode16_reg_reg,
                .size = 2,
        },
        /* ===========================
         * ADR
         * =========================== */
        {
                // adr Rd, label
                .mnemonic = "adr",
                .opcode = 0xa000,
                .operand_types = {OP_REG, OP_LABEL},
                .encoder = encode16_low_imm8,
                .size = 2,
        },
        /* ===========================
         * ADDS, SUBS
         * =========================== */
        {
                // adds Rd, #imm8
                .mnemonic = "adds",
                .opcode = 0x3000,
                .operand_types = {OP_REG, OP_IMM},
                .encoder = encode16_low_imm8,
                .size = 2,
        },
        {
                // adds Rd, Rn, #imm3
                .mnemonic = "adds",
                .opcode = 0x1c00,
                .operand_types = {OP_REG, OP_REG, OP_IMM},
                .encoder = encode16_low_low_imm3,
        },
        {
                // subs Rd, #imm8
                .mnemonic = "subs",
                .opcode = 0x3800,
                .operand_types = {OP_REG, OP_IMM},
                .encoder = encode16_low_imm8,
                .size = 2,
        },
        {
                // subs Rd, Rn, #imm3
                .mnemonic = "subs",
                .opcode = 0x1e00,
                .operand_types = {OP_REG, OP_REG, OP_IMM},
                .encoder = encode16_low_low_imm3,
                .size = 2,
        },
        /* ===========================
         * CMP
         * =========================== */
        {
                // cmp Rd, #imm8
                .mnemonic = "cmp",
                .opcode = 0x2800,
                .operand_types = {OP_REG, OP_IMM},
                .encoder = encode16_low_imm8,
                .size = 2,
        },
        {
                // cmp Rn, Rm (both low)
                .mnemonic = "cmp",
                .opcode = 0x4000,
                .operand_types = {OP_REG, OP_REG},
                .encoder = encode16_cmp_reg_reg,
                .size = 2,
        },
        /* ===========================
         * STRB, LDRB
         * =========================== */
        {
                // ldrb Rt, [Rn, Rm]
                .mnemonic = "ldrb",
                .opcode = 0x5c00,
                .operand_types = {OP_REG, OP_REG, OP_REG},
                .encoder = encode16_low_low_low,
                .size = 2,
        },
        {
                // strb Rt, [Rn, Rm]
                .mnemonic = "sdrb",
                .opcode = 0x5800,
                .operand_types = {OP_REG, OP_REG, OP_REG},
                .encoder = encode16_low_low_low,
                .size = 2,
        },
        {
                // ldrb Rt, [Rn, #imm5]
                .mnemonic = "ldrb",
                .opcode = 0x7800,
                .operand_types = {OP_REG, OP_REG, OP_IMM},
                .encoder = encode16_low_low_imm5,
                .size = 2,
        },
        {
                // strb Rt, [Rn, #imm5]
                .mnemonic = "strb",
                .opcode = 0x7000,
                .operand_types = {OP_REG, OP_REG, OP_IMM},
                .encoder = encode16_low_low_imm5,
                .size = 2,
        },
        /* ===========================
         * B, Bcc, BL, BX, BLX
         * =========================== */
        {
                // b<cc> label (pc relative, -256 to 254)
                // imm32 = SignExtend(imm8:'0', 32);
                .mnemonic = "b",
                .opcode = 0xd000,
                .conditional = true,
                .operand_types = {OP_LABEL},
                .encoder = encode16_branch_cond_imm8,
                .size = 2,
        },
        {
                // b label (pc relative, +/- 2KiB)
                .mnemonic = "b",
                .opcode = 0xe000,
                .conditional = false,
                .operand_types = {OP_LABEL},
                .encoder = encode16_branch_imm11,
                .size = 2,
        },
        {
                // bl label
                .mnemonic = "bl",
                .opcode = 0xf000'd000,
                .operand_types = {OP_LABEL},
                .encoder = encode32_branch_imm10_imm11,
                .size = 4,
        },
        {
                // blx Rd
                .mnemonic = "blx",
                .opcode = 0x4780,
                .operand_types = {OP_REG},
                .encoder = encode16_branch_reg,
                .size = 2,
        },
        {
                // bx Rd
                .mnemonic = "bx",
                .opcode = 0x4700,
                .operand_types = {OP_REG},
                .encoder = encode16_branch_reg,
                .size = 2,
        },
        /* ===========================
         * MISC
         * =========================== */
        {
                // svc #imm8
                .mnemonic = "svc",
                .opcode = 0xdf00,
                .operand_types = {OP_IMM},
                .encoder = encode16_imm8,
                .size = 2,
        },
};


int encode(struct Instruction *encoded, struct Operand operands[3]) {
        if (ends_with(encoded->mnemonic, ".w") || ends_with(encoded->mnemonic, ".W")) {
                encoded->q = WIDE;
                encoded->mnemonic[strlen(encoded->mnemonic) - 2] = 0;
        }

        if (ends_with(encoded->mnemonic, "al")) {
                encoded->cc = AL;
                encoded->conditional = true;
                encoded->mnemonic[strlen(encoded->mnemonic) - 2] = 0;
        }
        else if (ends_with(encoded->mnemonic, "eq")) {
                encoded->cc = EQ;
                encoded->conditional = true;
                encoded->mnemonic[strlen(encoded->mnemonic) - 2] = 0;
        }
        else if (ends_with(encoded->mnemonic, "ne")) {
                encoded->cc = NE;
                encoded->conditional = true;
                encoded->mnemonic[strlen(encoded->mnemonic) - 2] = 0;
        }
        else if (ends_with(encoded->mnemonic, "gt")) {
                encoded->cc = GT;
                encoded->conditional = true;
                encoded->mnemonic[strlen(encoded->mnemonic) - 2] = 0;
        }
        else if (ends_with(encoded->mnemonic, "ge")) {
                encoded->cc = GE;
                encoded->conditional = true;
                encoded->mnemonic[strlen(encoded->mnemonic) - 2] = 0;
        }
        else if (ends_with(encoded->mnemonic, "lt")) {
                encoded->cc = LT;
                encoded->conditional = true;
                encoded->mnemonic[strlen(encoded->mnemonic) - 2] = 0;
        }
        else if (ends_with(encoded->mnemonic, "le")) {
                encoded->cc = LE;
                encoded->conditional = true;
                encoded->mnemonic[strlen(encoded->mnemonic) - 2] = 0;
        }


        for (int i = 0; i < sizeof(instr_lookup) / sizeof(struct Instruction); ++i) {
                struct Instruction *instr = &instr_lookup[i];
                if (strcmp(encoded->mnemonic, instr->mnemonic) == 0 && encoded->conditional == instr->conditional &&
                    operands[0].type == instr->operand_types[0] && operands[1].type == instr->operand_types[1] &&
                    operands[2].type == instr->operand_types[2]) {
                        encoded->opcode = instr->opcode;
                        encoded->size = instr->size;
                        encoded->encoder = instr->encoder;
                        instr->encoder(encoded, operands);
                }
        }

        // if matching failed and the last letter is S, retry matching with interpreting it as a flag

        // if (ends_with(encoded->mnemonic, "s") || ends_with(encoded->mnemonic, "s")) {
        // encoded->mnemonic[strlen(encoded->mnemonic) - 1] = 0;
        // return encode(encoded->mnemonic, operands);
        // }

        // error?
        return 0;
}


//--------------------------------
// Parameter Parsing
//--------------------------------


enum Param_DFA_State { ERR = 0, SQ0, SQ1, SQ2, SQ3, SQ4, SQ5, SQ6, SQ7, SQ8, REG, IMM, LBL };

/*Abstraction Classes*/
enum Param_DFA_Transitions { TR_EMPTY = 0, TR_R, TR_09, TR_AZ, TR_FLOOR, TR_DOT, TR_HASH };

enum Param_DFA_State param_dfa[][9] = {
        /*
         * SQ0: init
         * SQ1: r
         * SQ2: r[0-9]
         * SQ3: r[0-9][0-9]
         * SQ4: [a-z_][a-z_0-9]*
         * SQ5: #[a-z0-9] check for conversion error later on*
         * */
        [ERR] = {},
        [SQ0] = {[TR_R] = SQ1, [TR_HASH] = SQ5, [TR_AZ] = SQ4, [TR_FLOOR] = SQ4, [TR_DOT] = SQ4},
        /* Accept register */
        [SQ1] = {[TR_R] = SQ4, [TR_09] = SQ2, [TR_AZ] = SQ4, [TR_FLOOR] = SQ4},
        [SQ2] = {[TR_R] = SQ4, [TR_09] = SQ3, [TR_AZ] = SQ4, [TR_FLOOR] = SQ4, [TR_EMPTY] = REG},
        [SQ3] = {[TR_R] = SQ4, [TR_09] = SQ4, [TR_AZ] = SQ4, [TR_FLOOR] = SQ4, [TR_EMPTY] = REG},
        /* Accept label */
        [SQ4] = {[TR_R] = SQ4, [TR_09] = SQ4, [TR_AZ] = SQ4, [TR_FLOOR] = SQ4, [TR_EMPTY] = LBL},
        /* Accept immediate */
        [SQ5] = {[TR_R] = SQ5, [TR_09] = SQ5, [TR_AZ] = SQ5, [TR_EMPTY] = IMM},
};


uint32_t str_to_imm(const char *str) {
        if (!str) {
                return 0;
        }

        if (strlen(str) == 1) {
                return str[0] - '0';
        }

        if (str[1] == 'x') {
                return strtoul(str + 2, nullptr, 16);
        }
        else if (str[1] == 'b') {
                return strtoul(str + 2, nullptr, 2);
        }

        return strtoul(str, nullptr, 10);
}

struct Operand determine_operand(const char *op) {
        enum Param_DFA_State state = SQ0;

        for (int j = 0; j <= strlen(op); ++j) {
                char c = op[j];

                if (c == 'r' || c == 'R') {
                        state = param_dfa[state][TR_R];
                }
                else if (c == '#') {
                        state = param_dfa[state][TR_HASH];
                }
                else if (c >= '0' && c <= '9') {
                        state = param_dfa[state][TR_09];
                }
                else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) {
                        state = param_dfa[state][TR_AZ];
                }
                else if (c == '_') {
                        state = param_dfa[state][TR_FLOOR];
                }
                else if (c == '.') {
                        state = param_dfa[state][TR_DOT];
                }
                else if (c == 0) {
                        state = param_dfa[state][TR_EMPTY];
                }
                else {
                        return (struct Operand){OP_UNRECOGNIZED};
                }
        }

        struct Operand operand = {};
        switch (state) {
                case REG:
                        operand.type = OP_REG;
                        operand.reg = strtoul(op + 1, nullptr, 10);
                        return operand;
                case IMM:
                        operand.type = OP_IMM;
                        operand.num = str_to_imm(op + 1);
                        return operand;
                case LBL:
                        if (strcasecmp(op, "fp") == 0) {
                                operand.type = OP_REG;
                                operand.reg = 11;
                        }
                        else if (strcasecmp(op, "ip") == 0) {
                                operand.type = OP_REG;
                                operand.reg = 12;
                        }
                        else if (strcasecmp(op, "sp") == 0) {
                                operand.type = OP_REG;
                                operand.reg = 13;
                        }
                        else if (strcasecmp(op, "lr") == 0) {
                                operand.type = OP_REG;
                                operand.reg = 14;
                        }
                        else if (strcasecmp(op, "pc") == 0) {
                                operand.type = OP_REG;
                                operand.reg = 15;
                        }
                        else {
                                operand.type = OP_LABEL;
                                for (int i = 0; i < labels_len; ++i) {
                                        if (strcmp(op, labels[i].name) == 0) {
                                                operand.addr = labels[i].address;
                                        }
                                }
                                // fixme: leave unresolved relocs for linker!
                        }
                        return operand;
                default:
                        return (struct Operand){OP_UNRECOGNIZED};
        }
}


//--------------------------------
// Line Operations
//--------------------------------


int assemble_line(char *line, const char *file, const unsigned int lineno, int pass, int fd) {
        char *comment = strstr(line, "//");
        if (comment) {
                *comment = 0;
        }

        const int line_begin = strspn(line, " \t");
        char *instr = strtok(line + line_begin, " \t");
        if (!instr) {
                return 0;
        }

        instr[strcspn(instr, " \t")] = 0;
        if (instr[0] == 0 || instr[0] == '\n') {
                return 0;
        }
        char *op;

        // is it a new label?
        if (pass == 0 && ends_with(instr, ":")) {
                if (labels_count + 1 > labels_len) {
                        void *new_labels = realloc(labels, sizeof(struct Label) * (labels_len + 5));
                        if (!new_labels) {
                                return -ENOMEM;
                        }
                        labels = new_labels;
                        labels_len += 5;
                }
                memset(labels[labels_count].name, 0, 32);
                memcpy(labels[labels_count].name, instr, strlen(instr) - 1);
                labels[labels_count].address = address;
                labels_count += 1;

                instr = strtok(nullptr, " \t");
                if (!instr) {
                        return 0;
                }

                instr[strcspn(instr, " \t")] = 0;
                if (instr[0] == 0 || instr[0] == '\n') {
                        return 0;
                }
        }
        if (pass == 1 && ends_with(instr, ":")) {
                instr = strtok(nullptr, " \t");
                if (!instr) {
                        return 0;
                }

                instr[strcspn(instr, " \t")] = 0;
                if (instr[0] == 0 || instr[0] == '\n') {
                        return 0;
                }
        }

        // is it a directive? .section .global, .balign, .align, .ascii, .asciz, .byte, .short, .word, .quad, .octa
        if (strcmp(instr, ".balign") == 0) {
                op = strtok(nullptr, " \t");

                char *c = op;
                while (*c) {
                        if (!(*c >= '0' && *c <= '9')) {
                                return -1; // wrong alignment!
                        }
                        c += 1;
                }

                uint32_t alignment = strtoul(op, nullptr, 10);
                uint32_t padding = address % alignment;
                if (pass == 1) {
                        char z[1] = {};
                        for (int i = 0; i < padding; ++i) {
                                write(fd, z, 1);
                        }
                }
                address += padding;
                return 0;
        }
        else if (strcmp(instr, ".asciz") == 0) {
                op = strtok(nullptr, "\"");
                op = strtok(nullptr, "\"");

                if (!op) {
                        return -1; // invalid format, no quotation marks found
                }

                if (pass == 1) {
                        printf("\x1b[91m%x:    ", address);
                        for (int i = 0; i <= strlen(op); ++i) {
                                printf("%x", op[i]);
                        }
                        printf("\x1b[0m");

                        write(fd, op, strlen(op) + 1);
                }
                address += strlen(op) + 1;
                return 0;
        }
        else if (instr[0] == '.') {
                return 0;
        }

        // determine operands
        struct Operand operands[3] = {};
        bool write_back = false;
        int i = 0;
        while ((op = strtok(nullptr, ",")) != nullptr && i < 3) {
                op = op + strspn(op, " \t");
                op[strcspn(op, " \t")] = 0;

                // todo: determine addressing types:
                // immediate, register direct, register shifted
                // register indirect,
                // pre-indexed, pre-indexed with write back
                // post-indexed

                if (ends_with(op, "!")) {
                        write_back = true;
                }

                if (op[0] == '[') {
                        op += 1;
                }
                if (op[strlen(op) - 1] == ']') {
                        op[strlen(op) - 1] = 0;
                }

                operands[i] = determine_operand(op);

                i += 1;
        }

        struct Instruction encoded = {};
        strcpy(encoded.mnemonic, instr);
        int rc = encode(&encoded, operands);
        if (pass == 1 && rc == 0) {
                if (address < 0x10) {
                        printf(" ");
                }
                printf("\x1b[91m%x:    %x\x1b[0m", address, encoded.encoding);
                write(fd, (void *) &encoded.encoding, encoded.size);
        }
        address += encoded.size;

        // printf("\t\x1b[91m[A]: Instr: %s\t", instr);
        // if (i) {
        //         printf("Oper: {");
        // }
        // for (int j = 0; j < i; ++j) {
        //         char *typename;
        //         switch (operands[j].type) {
        //                 case OP_IMM:
        //                         typename = "IMM";
        //                         break;
        //                 case OP_REG:
        //                         typename = "REG";
        //                         break;
        //                 case OP_LABEL:
        //                         typename = "LABEL";
        //                         break;
        //                 default:
        //                         typename = "??";
        //         }
        //         printf("%s: %s, ", typename, operands[j].val);
        // }
        // if (i) {
        //         printf("\b\b}\n\x1b[0m");
        // }


        return rc;
}

int main(int argc, char *argv[]) {
        if (argc < 2) {
                dprintf(2, "Not enough parameters supplied.\n\tUsage: %s [file]", argv[0]);
                return -1;
        }
        int o;
        const char *out_filename = "a.out";
        while ((o = getopt(argc, argv, "o:")) != -1) {
                switch (o) {
                        case 'o':
                                out_filename = optargs;
                                break;
                        default:
                                dprintf(2, "as: unknown option %c\n", (char) o);
                                return -1;
                }
        }

        int fd_src = open(argv[argc - 1], O_RDONLY, 0);
        if (fd_src < 0) {
                dprintf(2, "No such file: %s", argv[1]);
                return -1;
        }

        char line[128];

        char c[1];
        int i = 0;
        int j = 1;
        bool error = false;
        while (read(fd_src, c, 1) > 0) {
                if (c[0] == '\n') {
                        line[i] = 0;
                        if (strlen(line)) {
                                int rc = assemble_line(line, argv[argc - 1], j, 0, 1);
                                if (rc) {
                                        error = true;
                                }
                        }

                        i = 0;
                        j += 1;
                        continue;
                }
                line[i] = c[0];

                i += 1;
        }
        address = 0;

        if (error) {
                close(fd_src);
                return 1;
        }

        lseek(fd_src, 0, SEEK_SET);

        int fd_dst = open(out_filename, O_CREAT | O_WRONLY, 0644);
        if (fd_dst < 0) {
                dprintf(2, "as: unexpected error when creating output file.\n");
                close(fd_src);
                return -1;
        }
        i = 0;
        j = 1;
        while (read(fd_src, c, 1) > 0) {
                if (c[0] == '\n') {
                        line[i] = 0;
                        if (strlen(line)) {
                                char linecpy[80] = {};
                                strcpy(linecpy, line);
                                assemble_line(line, argv[argc - 1], j, 1, fd_dst);
                                printf("    %s\n", linecpy);
                        }

                        i = 0;
                        j += 1;
                        continue;
                }
                line[i] = c[0];

                i += 1;
        }
        free(labels);
        close(fd_src);
        close(fd_dst);
        return 0;
}
