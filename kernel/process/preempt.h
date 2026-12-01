#ifndef PREEMPT_H
#define PREEMPT_H

#ifdef __cplusplus
extern "C"
{
#endif

    // Dicetak oleh lapisan UI (kernel.cpp). Modul ini tidak menyentuh VGA.
    typedef void (*preempt_print_fn)(const char *text);

    // Menjalankan pengujian Round Robin preemptive:
    //   PIT 100 Hz -> IRQ0 -> dispatch() -> context switch via IRET.
    // Fungsi ini memasang IDT/PIC/PIT, menjalankan dua thread tanpa yield(),
    // lalu mematikan lagi IRQ0 sebelum kembali ke shell.
    void preempt_test_run(preempt_print_fn print);

#ifdef __cplusplus
}
#endif

#endif // PREEMPT_H
