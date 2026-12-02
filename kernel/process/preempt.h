#ifndef PREEMPT_H
#define PREEMPT_H

#ifdef __cplusplus
extern "C"
{
#endif

    // Dicetak oleh lapisan UI (kernel.cpp). Modul ini tidak menyentuh VGA
    // untuk ringkasan, tetapi menulis live trace ke baris VGA khusus.
    typedef void (*preempt_print_fn)(const char *text);

    // Menjalankan pengujian Round Robin preemptive:
    //   PIT 100 Hz -> IRQ0 -> dispatch() -> context switch via IRET.
    //
    // Parameter:
    //   thread_count     : jumlah thread uji (2-3)
    //   quantum_ticks    : panjang kuantum dalam tick PIT (1-10)
    //   disable_preempt  : 0 = preemption aktif, 1 = uji kontrol
    //                      (tick tetap berjalan, switch otomatis dimatikan)
    //
    // Fungsi ini memasang IDT/PIC/PIT, menjalankan thread tanpa yield(),
    // lalu mematikan lagi IRQ0 sebelum kembali ke shell.
    void preempt_test_run(
        preempt_print_fn print,
        unsigned int thread_count,
        unsigned int quantum_ticks,
        int disable_preempt);

#ifdef __cplusplus
}
#endif

#endif // PREEMPT_H
