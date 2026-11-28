/* PowerPC EABI makes main() call __eabi() first, which sets up the small-data
 * registers from linker-script symbols of the *main program*.  A program that
 * is loaded at runtime must not do that (and the symbols do not exist for it),
 * so provide an empty __eabi here; libgcc's real one is then not linked. */
void __eabi(void) {}
