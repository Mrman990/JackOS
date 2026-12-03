/*
 * preempt.c - bukti nyata Penjadwalan CPU Preemptive (Round Robin) untuk JackOS.
 *
 * Rantai preemption (bukan simulasi printf):
 *   PIT kanal 0 : 1193182 / 100 = 11931 -> IRQ0 tiap ~10 ms
 *   IDT gate 32 -> preempt_isr_timer -> preempt_dispatch()
 *   preempt_dispatch() menyimpan ESP frame interrupt, memilih thread READY
 *   berikutnya (melingkar), lalu assembly me-load ESP thread itu dan `iret`.
 *   `iret` memulihkan EIP thread baru = context switch yang sesungguhnya.
 *
 * Pengujian memakai thread spin A/B/C yang TIDAK memanggil yield().
 * Live trace ditulis langsung ke baris VGA khusus saat tick berjalan,
 * sehingga pergantian terlihat real-time, bukan hasil printf di akhir.
 * Modul ini tidak menyentuh cursor console utama.
 */

#include "preempt.h"
#include <stdint.h>

#define PIT_BASE_HZ        1193182u
#define TIMER_HZ           100u
#define QUANTUM_MIN        1u
#define QUANTUM_MAX        10u
#define THREADS_MIN        2u
#define THREADS_MAX        3u
#define SLICES_PER_THREAD  4u
#define TRACE_MAX          160u
#define DISPLAY_MAX        TRACE_MAX
#define STACK_SIZE         8192u

#define PIC1_CMD 0x20
#define PIC1_DAT 0x21
#define PIC2_CMD 0xA0
#define PIC2_DAT 0xA1
#define PIC_EOI  0x20

static inline uint8_t inb(uint16_t port)
{
    uint8_t r;
    __asm__ __volatile__("inb %1, %0" : "=a"(r) : "Nd"(port));
    return r;
}

static inline void outb(uint16_t port, uint8_t value)
{
    __asm__ __volatile__("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline void io_wait(void)
{
    outb(0x80, 0);
}

static inline void cli(void)
{
    __asm__ __volatile__("cli");
}

static inline void sti(void)
{
    __asm__ __volatile__("sti");
}

/* ------------------------------------------------------------------ */
/* ISR: susunan stack harus sama dengan init_stack() di bawah.         */
/* Setelah prologue:                                                  */
/*   GS FS ES DS EDI ESI EBP EBX EDX ECX EAX EIP CS EFLAGS              */
/* ------------------------------------------------------------------ */

volatile uint32_t preempt_reason; /* 0 = IRQ0 timer, 1 = int software */

uint32_t preempt_dispatch(uint32_t frame_esp);

__asm__(
    ".text\n"
    ".extern preempt_reason\n"
    ".extern preempt_dispatch\n"
    ".globl preempt_isr_timer\n"
    ".globl preempt_isr_yield\n"
    "preempt_isr_timer:\n"
    "    movl $0, preempt_reason\n"
    "    jmp preempt_isr_common\n"
    "preempt_isr_yield:\n"
    "    movl $1, preempt_reason\n"
    "    jmp preempt_isr_common\n"
    "preempt_isr_common:\n"
    "    cli\n"
    "    pushl %eax\n"
    "    pushl %ecx\n"
    "    pushl %edx\n"
    "    pushl %ebx\n"
    "    pushl %ebp\n"
    "    pushl %esi\n"
    "    pushl %edi\n"
    "    pushl %ds\n"
    "    pushl %es\n"
    "    pushl %fs\n"
    "    pushl %gs\n"
    "    movl %esp, %eax\n"
    "    pushl %eax\n"
    "    call preempt_dispatch\n"
    "    addl $4, %esp\n"
    "    movl %eax, %esp\n"
    "    popl %gs\n"
    "    popl %fs\n"
    "    popl %es\n"
    "    popl %ds\n"
    "    popl %edi\n"
    "    popl %esi\n"
    "    popl %ebp\n"
    "    popl %ebx\n"
    "    popl %edx\n"
    "    popl %ecx\n"
    "    popl %eax\n"
    "    iret\n");

/* ------------------------------------------------------------------ */
/* Thread Control Block khusus pengujian                               */
/* ------------------------------------------------------------------ */

typedef enum
{
    PSTATE_NEW,
    PSTATE_READY,
    PSTATE_RUNNING,
    PSTATE_TERMINATED
} pstate_t;

#define STATE_LOG_MAX 48u

typedef struct pthread
{
    char ch;
    volatile uint32_t cpu_ticks; /* diubah IRQ0, dibaca thread */
    volatile uint32_t work;      /* pekerjaan thread, bertambah di loop */
    uint32_t slice;
    uint32_t switches;
    pstate_t state;
    char state_log[STATE_LOG_MAX];
    uint32_t state_log_len;
    uint8_t stack[STACK_SIZE] __attribute__((aligned(16)));
    uint32_t esp;
    struct pthread *next;
    void (*entry)(struct pthread *);
} pthread_t;

static pthread_t threads[THREADS_MAX];
static pthread_t *current_thread = 0;
static pthread_t *queue_head = 0;
static pthread_t *queue_tail = 0;
static uint32_t idle_esp = 0;
static volatile uint32_t ticks = 0;
static char trace[TRACE_MAX];
static uint32_t trace_count = 0;
static char dispatch_log[TRACE_MAX];
static uint32_t dispatch_count = 0;

/* Konfigurasi per pengujian. */
static uint32_t cfg_threads = 2;
static uint32_t cfg_quantum = 5;
static uint32_t cfg_spin_ticks = 20;
static int cfg_disable_preempt = 0;

/* Baris VGA untuk live trace (tidak memakai cursor console). */
static int rt_isr_row = 20;
static int rt_thread_row = 21;
static int rt_info_row = 24;
static uint32_t rt_col[25];

/* ------------------------------------------------------------------ */
/* Live trace ke VGA (real-time, saat tick berjalan)                   */
/* ------------------------------------------------------------------ */

#define VGA_TEXT ((volatile uint16_t *)0xB8000)

static void rt_cell(int row, int col, char ch)
{
    if (row < 0 || row >= 25 || col < 0 || col >= 80)
        return;

    VGA_TEXT[row * 80 + col] = (uint16_t)(uint8_t)ch | 0x0F00u;
}

static void rt_clear_row(int row)
{
    if (row < 0 || row >= 25)
        return;

    for (int c = 0; c < 80; c++)
        rt_cell(row, c, ' ');

    rt_col[row] = 0;
}

static void rt_puts(int row, const char *s)
{
    if (row < 0 || row >= 25)
        return;

    while (*s)
    {
        rt_cell(row, (int)rt_col[row], *s++);
        rt_col[row]++;
    }
}

static void rt_put(int row, char ch)
{
    if (row < 0 || row >= 25)
        return;

    if (rt_col[row] < 80)
    {
        rt_cell(row, (int)rt_col[row], ch);
        rt_col[row]++;
    }
}

/* Tulis bilangan desimal rata kanan pada kolom tertentu. */
static void rt_num_pad(int row, int col, uint32_t value, int width)
{
    char buf[12];
    int n = 0;

    if (value == 0)
    {
        buf[n++] = '0';
    }
    else
    {
        while (value > 0)
        {
            buf[n++] = (char)('0' + (value % 10));
            value /= 10;
        }
    }

    for (int i = 0; i < width; i++)
    {
        int idx = n - (width - i);
        rt_cell(row, col + i, idx >= 0 ? buf[idx] : ' ');
    }

    rt_col[row] = (uint32_t)(col + width);
}

static void rt_begin(int isr_row, int thread_row)
{
    rt_clear_row(isr_row);
    rt_clear_row(thread_row);
    rt_puts(isr_row, "IRQ0   : ");
    rt_puts(thread_row, "THREAD : ");

    /* Baris status: memperlihatkan progres tick secara real-time. */
    rt_clear_row(rt_info_row);
    rt_puts(rt_info_row, "TICK: ");
    rt_num_pad(rt_info_row, 6, 0, 6);
    rt_puts(rt_info_row, "  KUANTUM: ");
    rt_num_pad(rt_info_row, 23, cfg_quantum, 2);
    rt_puts(rt_info_row, " tick  THREAD: ");
    rt_num_pad(rt_info_row, 40, cfg_threads, 2);
    rt_puts(rt_info_row, "  MODE: ");
    rt_puts(rt_info_row, cfg_disable_preempt ? "TANPA PREEMPTION" : "PREEMPTIVE");
}

/* ------------------------------------------------------------------ */
/* IDT + PIC + PIT                                                     */
/* ------------------------------------------------------------------ */

typedef struct
{
    uint16_t base_low;
    uint16_t selector;
    uint8_t zero;
    uint8_t flags;
    uint16_t base_high;
} __attribute__((packed)) idt_entry_t;

typedef struct
{
    uint16_t limit;
    uint32_t base;
} __attribute__((packed)) idt_ptr_t;

extern void preempt_isr_timer(void);
extern void preempt_isr_yield(void);

static idt_entry_t idt[48];
static idt_ptr_t idtr;
static uint16_t code_seg = 0x08;
static uint16_t data_seg = 0x10;
static int installed = 0;

static void idt_set_gate(int index, uint32_t base, uint16_t selector, uint8_t flags)
{
    idt[index].base_low = (uint16_t)(base & 0xFFFF);
    idt[index].base_high = (uint16_t)((base >> 16) & 0xFFFF);
    idt[index].selector = selector;
    idt[index].zero = 0;
    idt[index].flags = flags;
}

static void install_timer(void)
{
    uint32_t cs;
    uint32_t ds;
    uint32_t divisor = PIT_BASE_HZ / TIMER_HZ;

    cli();

    __asm__ __volatile__("mov %%cs, %0" : "=r"(cs));
    __asm__ __volatile__("mov %%ds, %0" : "=r"(ds));
    code_seg = (uint16_t)cs;
    data_seg = (uint16_t)ds;
    (void)data_seg; /* dipakai lewat init_stack() */

    /* PIC: IRQ0-15 dipetakan ke vektor 32-47, semua IRQ dimask dulu. */
    outb(PIC1_CMD, 0x11); io_wait();
    outb(PIC2_CMD, 0x11); io_wait();
    outb(PIC1_DAT, 0x20); io_wait();
    outb(PIC2_DAT, 0x28); io_wait();
    outb(PIC1_DAT, 0x04); io_wait();
    outb(PIC2_DAT, 0x02); io_wait();
    outb(PIC1_DAT, 0x01); io_wait();
    outb(PIC2_DAT, 0x01); io_wait();
    outb(PIC1_DAT, 0xFF);
    outb(PIC2_DAT, 0xFF);

    for (int i = 0; i < 48; i++)
        idt_set_gate(i, (uint32_t)preempt_isr_timer, code_seg, 0x8E);

    /* Vektor 33 dipakai thread saat selesai: switch tanpa menunggu tick. */
    idt_set_gate(33, (uint32_t)preempt_isr_yield, code_seg, 0x8E);

    idtr.limit = (uint16_t)(sizeof(idt) - 1);
    idtr.base = (uint32_t)&idt;
    __asm__ __volatile__("lidt %0" : : "m"(idtr));

    outb(0x43, 0x36);
    outb(0x40, (uint8_t)(divisor & 0xFF));
    outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));

    /* Buka HANYA IRQ0. IRQ1 (keyboard) harus dimask: tombol yang masih
       tertekan saat menu dipilih bisa memicu yield palsu lewat gate 33. */
    outb(PIC2_DAT, 0xFF);
    outb(PIC1_DAT, 0xFEu);

    installed = 1;
    /* sengaja tidak sti(): caller yang menyalakan interrupt setelah state siap */
}

static void remove_timer(void)
{
    cli();
    installed = 0;

    /* JackOS melakukan polling keyboard, jadi aman mematikan semua IRQ
       setelah pengujian. Tidak ada interrupt liar yang mengganggu shell. */
    outb(PIC1_DAT, 0xFF);
    outb(PIC2_DAT, 0xFF);

    /* Mode 3 dengan divisor 0 = hitungan terbesar; IRQ0 tetap dimask. */
    outb(0x43, 0x36);
    outb(0x40, 0x00);
    outb(0x40, 0x00);
}

/* ------------------------------------------------------------------ */
/* Status thread + log transisi                                        */
/* ------------------------------------------------------------------ */

static char state_letter(pstate_t s)
{
    switch (s)
    {
    case PSTATE_NEW:
        return 'N';
    case PSTATE_READY:
        return 'R';
    case PSTATE_RUNNING:
        return 'U';
    case PSTATE_TERMINATED:
        return 'T';
    }

    return '?';
}

static void set_state(pthread_t *t, pstate_t s)
{
    if (!t || t->state == s)
        return;

    t->state = s;

    if (t->state_log_len < STATE_LOG_MAX - 2)
    {
        if (t->state_log_len > 0)
            t->state_log[t->state_log_len++] = '>';

        t->state_log[t->state_log_len++] = state_letter(s);
        t->state_log[t->state_log_len] = '\0';
    }
}

/* ------------------------------------------------------------------ */
/* Queue + context switch                                              */
/* ------------------------------------------------------------------ */

static void enqueue(pthread_t *t)
{
    t->next = 0;

    if (!queue_head)
    {
        queue_head = t;
        queue_tail = t;
        return;
    }

    queue_tail->next = t;
    queue_tail = t;
}

static pthread_t *dequeue(void)
{
    pthread_t *t = queue_head;

    if (!t)
        return 0;

    queue_head = t->next;
    if (!queue_head)
        queue_tail = 0;

    t->next = 0;
    return t;
}

uint32_t preempt_dispatch(uint32_t frame_esp)
{
    pthread_t *previous;

    /* EOI dikirim sebelum pindah stack, sama seperti referensi HexaOS. */
    outb(PIC1_CMD, PIC_EOI);

    if (!installed)
        return frame_esp;

    if (preempt_reason == 0)
    {
        ticks++;
        rt_num_pad(rt_info_row, 6, ticks, 6);
    }

    previous = current_thread;

    if (current_thread)
    {
        pthread_t *t = current_thread;
        t->esp = frame_esp; /* simpan titik lanjut di frame interrupt */

        if (preempt_reason == 0)
        {
            t->cpu_ticks++;
            t->slice++;

            if (trace_count < TRACE_MAX)
                trace[trace_count++] = t->ch;

            /* Live trace: ditulis saat tick benar-benar terjadi. */
            rt_put(rt_isr_row, t->ch);

            /* Preemption terjadi di sini, tanpa yield() dari thread. */
            if (!cfg_disable_preempt &&
                t->slice >= cfg_quantum &&
                t->cpu_ticks < cfg_spin_ticks)
            {
                t->slice = 0;
                set_state(t, PSTATE_READY);
                enqueue(t);
                current_thread = 0;
            }
        }
        else
        {
            /* Thread selesai (TERMINATED) tidak masuk queue lagi. */
            if (t->state == PSTATE_RUNNING)
            {
                set_state(t, PSTATE_READY);
                enqueue(t);
            }
            current_thread = 0;
        }
    }
    else
    {
        /* Sedang di shell: simpan frame idle supaya bisa dilanjutkan nanti. */
        idle_esp = frame_esp;
    }

    if (!current_thread)
        current_thread = dequeue();

    if (!current_thread)
        return idle_esp;

    set_state(current_thread, PSTATE_RUNNING);

    /* Hitung hanya pergantian thread yang benar-benar terjadi. */
    if (current_thread != previous)
    {
        current_thread->switches++;

        if (dispatch_count < TRACE_MAX)
            dispatch_log[dispatch_count++] = current_thread->ch;

        rt_put(rt_isr_row, '|');
    }

    return current_thread->esp; /* assembly akan `iret` ke thread ini */
}

/* ------------------------------------------------------------------ */
/* Siklus hidup thread                                                 */
/* ------------------------------------------------------------------ */

static void spinner(pthread_t *t)
{
    uint32_t last_tick = t->cpu_ticks;

    /* Loop sengaja tanpa yield(): hanya menunggu sampai kuantum CPU
       terkumpul dari IRQ0. Tidak ada printf di sini. */
    while (t->cpu_ticks < cfg_spin_ticks)
    {
        t->work++;

        /* Live trace yang ditulis oleh thread itu sendiri. */
        if (t->cpu_ticks != last_tick)
        {
            last_tick = t->cpu_ticks;
            rt_put(rt_thread_row, t->ch);
        }
    }
}

static void preempt_trampoline(void)
{
    pthread_t *t = current_thread;

    if (t && t->entry)
        t->entry(t);

    /* Selesai: matikan interrupt, tandai TERMINATED, lalu paksa switch. */
    cli();

    if (current_thread)
        set_state(current_thread, PSTATE_TERMINATED);

    /* int 0x21 tetap masuk walaupun IF = 0 (interrupt gate software). */
    __asm__ __volatile__("int $0x21");

    for (;;)
        __asm__ __volatile__("hlt");
}

static void init_stack(pthread_t *t)
{
    uint32_t *sp = (uint32_t *)(t->stack + STACK_SIZE);

    /* Frame palsu agar `iret` pertama masuk ke preempt_trampoline.
       Urutan harus kebalikan dari push di ISR. */
    *--sp = 0x202u;                                  /* EFLAGS: IF = 1 */
    *--sp = (uint32_t)code_seg;                      /* CS */
    *--sp = (uint32_t)(uintptr_t)preempt_trampoline; /* EIP */
    *--sp = 0u;                                      /* EAX */
    *--sp = 0u;                                      /* ECX */
    *--sp = 0u;                                      /* EDX */
    *--sp = 0u;                                      /* EBX */
    *--sp = 0u;                                      /* EBP */
    *--sp = 0u;                                      /* ESI */
    *--sp = 0u;                                      /* EDI */
    *--sp = (uint32_t)data_seg;                      /* DS */
    *--sp = (uint32_t)data_seg;                      /* ES */
    *--sp = (uint32_t)data_seg;                      /* FS */
    *--sp = (uint32_t)data_seg;                      /* GS */

    t->esp = (uint32_t)(uintptr_t)sp;
}

/* ------------------------------------------------------------------ */
/* Serial log (bukan UI) + pembentuk teks                             */
/* ------------------------------------------------------------------ */

static void serial_init(void)
{
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x01); /* 115200 baud */
    outb(0x3F8 + 3, 0x03); /* 8N1 */
    outb(0x3F8 + 2, 0x00);
}

static void serial_puts(const char *s)
{
    while (*s)
    {
        while (!(inb(0x3F8 + 5) & 0x20))
        {
        }
        outb(0x3F8, (uint8_t)*s++);
    }
}

typedef struct
{
    char buf[192];
    int len;
} sb_t;

static void sb_reset(sb_t *b)
{
    b->len = 0;
    b->buf[0] = '\0';
}

static void sb_char(sb_t *b, char c)
{
    if (b->len < (int)sizeof(b->buf) - 1)
        b->buf[b->len++] = c;
    b->buf[b->len] = '\0';
}

static void sb_str(sb_t *b, const char *s)
{
    while (*s)
        sb_char(b, *s++);
}

static void sb_num(sb_t *b, uint32_t v)
{
    char digits[12];
    int n = 0;

    if (v == 0)
    {
        sb_char(b, '0');
        return;
    }

    while (v > 0)
    {
        digits[n++] = (char)('0' + (v % 10));
        v /= 10;
    }

    while (n > 0)
        sb_char(b, digits[--n]);
}

/* Bilangan desimal rata kanan dengan lebar tetap. */
static void sb_num_pad(sb_t *b, uint32_t v, int width)
{
    char digits[12];
    int n = 0;

    if (v == 0)
    {
        digits[n++] = '0';
    }
    else
    {
        while (v > 0)
        {
            digits[n++] = (char)('0' + (v % 10));
            v /= 10;
        }
    }

    for (int i = 0; i < width; i++)
    {
        int idx = n - (width - i);
        sb_char(b, idx >= 0 ? digits[idx] : ' ');
    }
}

static void sb_emit(sb_t *b, preempt_print_fn print)
{
    if (print)
        print(b->buf);
    serial_puts(b->buf);
}

static void sb_trace(sb_t *b, const char *src, uint32_t count)
{
    uint32_t shown = count < DISPLAY_MAX ? count : DISPLAY_MAX;

    for (uint32_t i = 0; i < shown; i++)
        sb_char(b, src[i]);

    if (count > shown)
        sb_str(b, "...");
}

/* Rincian proses eksekusi: kelompokkan tick yang dijalankan thread sama.
 * Contoh keluaran:
 *   tick   1-  5 : A
 *   tick   6- 10 : B   (switch A->B)
 *   tick  11- 15 : A   (switch B->A)
 */
static void print_execution_timeline(sb_t *b, preempt_print_fn print)
{
    uint32_t i = 0;
    char previous = 0;

    while (i < trace_count)
    {
        char ch = trace[i];
        uint32_t start = i + 1;
        uint32_t end = start;

        while (i + 1 < trace_count && trace[i + 1] == ch)
        {
            i++;
            end++;
        }

        sb_reset(b);
        sb_str(b, "  tick ");
        sb_num_pad(b, start, 3);
        sb_str(b, "-");
        sb_num_pad(b, end, 3);
        sb_str(b, " : ");
        sb_char(b, ch);

        if (previous != 0 && previous != ch)
        {
            sb_str(b, "   (switch ");
            sb_char(b, previous);
            sb_str(b, "->");
            sb_char(b, ch);
            sb_str(b, ")");
        }

        sb_str(b, "\n");
        sb_emit(b, print);

        previous = ch;
        i++;
    }
}

/* Jejak harus bergantian per kuantum: AAAA BBBB AAAA BBBB ... */
static int verify_pattern(void)
{
    uint32_t total = cfg_threads * cfg_spin_ticks;

    if (trace_count != total)
        return 0;

    for (uint32_t i = 0; i < trace_count; i++)
    {
        uint32_t idx = cfg_disable_preempt
                           ? (i / cfg_spin_ticks)
                           : ((i / cfg_quantum) % cfg_threads);

        if (idx >= cfg_threads || trace[i] != (char)('A' + idx))
            return 0;
    }

    return 1;
}

static void print_thread_values(
    sb_t *b,
    const char *label,
    preempt_print_fn print,
    int show_ticks)
{
    sb_reset(b);
    sb_str(b, label);

    for (uint32_t i = 0; i < cfg_threads; i++)
    {
        if (i > 0)
            sb_str(b, ", ");

        sb_char(b, threads[i].ch);
        sb_str(b, "=");

        if (show_ticks)
            sb_num(b, threads[i].cpu_ticks);
        else
            sb_num(b, threads[i].switches);
    }

    if (!show_ticks)
    {
        uint32_t total = 0;

        for (uint32_t i = 0; i < cfg_threads; i++)
            total += threads[i].switches;

        sb_str(b, " (total ");
        sb_num(b, total);
        sb_str(b, ")");
    }

    sb_str(b, "\n");
    sb_emit(b, print);
}

/* ------------------------------------------------------------------ */
/* Entry point dipanggil menu (lihat kernel.cpp)                      */
/* ------------------------------------------------------------------ */

void preempt_test_run(
    preempt_print_fn print,
    unsigned int thread_count,
    unsigned int quantum_ticks,
    int disable_preempt)
{
    sb_t line;
    uint32_t start;
    uint32_t timeout;
    int passed;

    /* Validasi konfigurasi dari input pengguna. */
    cfg_threads = thread_count;
    if (cfg_threads < THREADS_MIN)
        cfg_threads = THREADS_MIN;
    if (cfg_threads > THREADS_MAX)
        cfg_threads = THREADS_MAX;

    cfg_quantum = quantum_ticks;
    if (cfg_quantum < QUANTUM_MIN)
        cfg_quantum = QUANTUM_MIN;
    if (cfg_quantum > QUANTUM_MAX)
        cfg_quantum = QUANTUM_MAX;

    cfg_spin_ticks = cfg_quantum * SLICES_PER_THREAD;
    cfg_disable_preempt = disable_preempt ? 1 : 0;

    if (cfg_disable_preempt)
    {
        rt_isr_row = 22;
        rt_thread_row = 23;
        rt_clear_row(rt_isr_row);
        rt_clear_row(rt_thread_row);
    }
    else
    {
        rt_isr_row = 20;
        rt_thread_row = 21;

        /* Bersihkan seluruh area live trace dari pengujian sebelumnya. */
        rt_clear_row(20);
        rt_clear_row(21);
        rt_clear_row(22);
        rt_clear_row(23);
    }

    rt_begin(rt_isr_row, rt_thread_row);

    serial_init();
    install_timer();

    /* Reset seluruh state pengujian. */
    ticks = 0;
    trace_count = 0;
    dispatch_count = 0;
    idle_esp = 0;
    queue_head = 0;
    queue_tail = 0;
    current_thread = 0;
    preempt_reason = 0;

    for (uint32_t i = 0; i < cfg_threads; i++)
    {
        pthread_t *t = &threads[i];

        t->ch = (char)('A' + i);
        t->cpu_ticks = 0;
        t->work = 0;
        t->slice = 0;
        t->switches = 0;
        t->next = 0;
        t->entry = spinner;
        t->state = PSTATE_NEW;
        t->state_log[0] = 'N';
        t->state_log[1] = '\0';
        t->state_log_len = 1;
        init_stack(t);

        /* NEW -> READY, masuk Ready Queue. */
        set_state(t, PSTATE_READY);
        enqueue(t);
    }

    start = ticks;
    sti();

    /* Shell menunggu dengan HLT; IRQ0 yang membangunkan dan menggilir CPU. */
    timeout = cfg_threads * cfg_spin_ticks + 100u;

    while ((ticks - start) < timeout)
    {
        int done = 1;

        for (uint32_t i = 0; i < cfg_threads; i++)
        {
            if (threads[i].state != PSTATE_TERMINATED)
            {
                done = 0;
                break;
            }
        }

        if (done)
            break;

        __asm__ __volatile__("hlt");
    }

    cli();

    /* Timeout pengaman: jangan sampai menu menggantung. */
    for (uint32_t i = 0; i < cfg_threads; i++)
        if (threads[i].state != PSTATE_TERMINATED)
            set_state(&threads[i], PSTATE_TERMINATED);

    remove_timer();
    sti();
    passed = verify_pattern();

    if (!cfg_disable_preempt)
    {
        sb_reset(&line);
        sb_str(&line, "=== PENGUJIAN CPU PREEMPTIVE (ROUND ROBIN) ===\n");
        sb_emit(&line, print);

        sb_reset(&line);
        sb_str(&line, "PIT 100 Hz | kuantum ");
        sb_num(&line, cfg_quantum);
        sb_str(&line, " tick = ");
        sb_num(&line, cfg_quantum * 10u);
        sb_str(&line, " ms | ");
        sb_num(&line, cfg_threads);
        sb_str(&line, " thread tanpa yield()\n");
        sb_emit(&line, print);

        sb_reset(&line);
        sb_str(&line, "Jejak giliran : ");
        sb_trace(&line, trace, trace_count);
        sb_str(&line, "\n");
        sb_emit(&line, print);

        sb_reset(&line);
        sb_str(&line, "Proses eksekusi:\n");
        sb_emit(&line, print);
        print_execution_timeline(&line, print);

        sb_reset(&line);
        sb_str(&line, "Dispatch order: ");
        sb_trace(&line, dispatch_log, dispatch_count);
        sb_str(&line, "\n");
        sb_emit(&line, print);

        print_thread_values(&line, "CPU tick      : ", print, 1);
        print_thread_values(&line, "Context switch: ", print, 0);

        for (uint32_t i = 0; i < cfg_threads; i++)
        {
            sb_reset(&line);
            sb_str(&line, "Transisi ");
            sb_char(&line, threads[i].ch);
            sb_str(&line, "    : ");
            sb_str(&line, threads[i].state_log);
            sb_str(&line, "\n");
            sb_emit(&line, print);
        }

        sb_reset(&line);
        sb_str(&line, "Status akhir  : ");

        for (uint32_t i = 0; i < cfg_threads; i++)
        {
            if (i > 0)
                sb_str(&line, ", ");

            sb_char(&line, threads[i].ch);
            sb_str(&line, "=");
            sb_str(&line, threads[i].state == PSTATE_TERMINATED
                              ? "TERMINATED"
                              : "BELUM SELESAI");
        }

        sb_str(&line, "\n");
        sb_emit(&line, print);

        sb_reset(&line);
        sb_str(&line, passed
                         ? "HASIL: LULUS - giliran bergantian otomatis via IRQ0 + iret.\n"
                         : "HASIL: GAGAL - jejak/switch tidak sesuai Round Robin.\n");
        sb_emit(&line, print);
    }
    else
    {
        sb_reset(&line);
        sb_str(&line, "\n=== KONTROL: TANPA PREEMPTION ===\n");
        sb_emit(&line, print);

        sb_reset(&line);
        sb_str(&line, "PIT tetap tick, tetapi switch otomatis dimatikan.\n");
        sb_emit(&line, print);

        sb_reset(&line);
        sb_str(&line, "Jejak kontrol : ");
        sb_trace(&line, trace, trace_count);
        sb_str(&line, "\n");
        sb_emit(&line, print);

        sb_reset(&line);
        sb_str(&line, "Proses eksekusi kontrol:\n");
        sb_emit(&line, print);
        print_execution_timeline(&line, print);

        print_thread_values(&line, "Dispatch non-preempt: ", print, 0);

        sb_reset(&line);
        sb_str(&line, passed
                         ? "HASIL KONTROL: LULUS - thread berurutan tanpa preemption.\n"
                         : "HASIL KONTROL: GAGAL - masih ada pergantian otomatis.\n");
        sb_emit(&line, print);
    }
}
