// trapchk.c -- see trapseq.S. main() returns trapseq()'s code: 0 = pass.
int trapseq(void);
int main(int argc, char** argv) { (void)argc; (void)argv; return trapseq(); }
