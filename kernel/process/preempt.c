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
 * Pengujian memakai dua thread spin A/B yang TIDAK memanggil yield().
 * Karena kuantum 5 tick, jejaknya harus AAAAA BBBBB AAAAA BBBBB ...
 * Modul ini tidak menyentuh UI: semua teks dikirim lewat callback print.
 */

#include "preempt.h"
#include <stdint.h>

#define PIT_BASE_HZ   1193182u
#define TIMER_HZ      100u
#define QUANTUM_TICKS 5u                 /* 5 x 10 ms = 50 ms */
#define SPIN_TICKS    15u                /* 150 ms CPU per thread */
#define TRACE_MAX     64u
#define STACK_SIZE    8192u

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

typedef struct pthread
{
    char ch;
    volatile uint32_t cpu_ticks; /* diubah IRQ0, dibaca thread */
    uint32_t slice;
    uint32_t switches;
    pstate_t state;
    uint8_t stack[STACK_SIZE] __attribute__((aligned(16)));
    uint32_t esp;
    struct pthread *next;
    void (*entry)(struct pthread *);
} pthread_t;

static pthread_t threads[2];
static pthread_t *current_thread = 0;
static pthread_t *queue_head = 0;
static pthread_t *queue_tail = 0;
static uint32_t idle_esp = 0;
static volatile uint32_t ticks = 0;
static char trace[TRACE_MAX];
static uint32_t trace_count = 0;
static char dispatch_log[TRACE_MAX];
static uint32_t dispatch_count = 0;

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
        ticks++;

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

            /* Preemption terjadi di sini, tanpa yield() dari thread. */
            if (t->slice >= QUANTUM_TICKS && t->cpu_ticks < SPIN_TICKS)
            {
                t->slice = 0;
                t->state = PSTATE_READY;
                enqueue(t);
                current_thread = 0;
            }
        }
        else
        {
            /* Thread selesai (TERMINATED) tidak masuk queue lagi. */
            if (t->state == PSTATE_RUNNING)
            {
                t->state = PSTATE_READY;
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

    current_thread->state = PSTATE_RUNNING;

    /* Hitung hanya pergantian thread yang benar-benar terjadi. */
    if (current_thread != previous)
    {
        current_thread->switches++;
        if (dispatch_count < TRACE_MAX)
            dispatch_log[dispatch_count++] = current_thread->ch;
    }

    return current_thread->esp; /* assembly akan `iret` ke thread ini */
}

/* ------------------------------------------------------------------ */
/* Siklus hidup thread                                                 */
/* ------------------------------------------------------------------ */

static void spinner(pthread_t *t)
{
    /*_loop sengaja tanpa yield(): hanya menunggu sampai kuantum CPU
       terkumpul dari IRQ0. Tidak ada printf di sini. */
    while (t->cpu_ticks < SPIN_TICKS)
    {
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
        current_thread->state = PSTATE_TERMINATED;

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

static void sb_emit(sb_t *b, preempt_print_fn print)
{
    if (print)
        print(b->buf);
    serial_puts(b->buf);
}

static const char *state_name(pstate_t s)
{
    switch (s)
    {
    case PSTATE_NEW:
        return "NEW";
    case PSTATE_READY:
        return "READY";
    case PSTATE_RUNNING:
        return "RUNNING";
    case PSTATE_TERMINATED:
        return "TERMINATED";
    }
    return "?";
}

/* Jejak harus bergantian per kuantum: AAAAA BBBBB AAAAA BBBBB ... */
static int verify_pattern(void)
{
    if (trace_count != 2u * SPIN_TICKS)
        return 0;

    for (uint32_t i = 0; i < trace_count; i++)
    {
        char expected = ((i / QUANTUM_TICKS) % 2u == 0) ? 'A' : 'B';
        if (trace[i] != expected)
            return 0;
    }

    if (threads[0].switches < 2 || threads[1].switches < 2)
        return 0;

    return 1;
}

/* ------------------------------------------------------------------ */
/* Entry point dipanggil menu (lihat kernel.cpp)                      */
/* ------------------------------------------------------------------ */

void preempt_test_run(preempt_print_fn print)
{
    sb_t line;
    uint32_t start;
    int passed;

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

    for (int i = 0; i < 2; i++)
    {
        pthread_t *t = &threads[i];

        t->ch = (i == 0) ? 'A' : 'B';
        t->cpu_ticks = 0;
        t->slice = 0;
        t->switches = 0;
        t->state = PSTATE_NEW;
        t->next = 0;
        t->entry = spinner;
        init_stack(t);
        enqueue(t); /* NEW -> READY, masuk Ready Queue */
    }

    start = ticks;
    sti();

    /* Shell menunggu dengan HLT; IRQ0 yang membangunkan dan menggilir CPU. */
    while (!(threads[0].state == PSTATE_TERMINATED &&
             threads[1].state == PSTATE_TERMINATED) &&
           (ticks - start) < 500u)
    {
        __asm__ __volatile__("hlt");
    }

    cli();

    /* Timeout pengaman: jangan sampai menu menggantung. */
    for (int i = 0; i < 2; i++)
        if (threads[i].state != PSTATE_TERMINATED)
            threads[i].state = PSTATE_TERMINATED;

    remove_timer();
    sti();
    passed = verify_pattern();

    sb_reset(&line);
    sb_str(&line, "=== PENGUJIAN CPU PREEMPTIVE (ROUND ROBIN) ===\n");
    sb_emit(&line, print);

    sb_reset(&line);
    sb_str(&line, "PIT 100 Hz | kuantum 5 tick = 50 ms | 2 thread tanpa yield()\n");
    sb_emit(&line, print);

    sb_reset(&line);
    sb_str(&line, "Jejak giliran : ");
    for (uint32_t i = 0; i < trace_count; i++)
        sb_char(&line, trace[i]);
    sb_str(&line, "\n");
    sb_emit(&line, print);

    sb_reset(&line);
    sb_str(&line, "Dispatch order: ");
    for (uint32_t i = 0; i < dispatch_count; i++)
        sb_char(&line, dispatch_log[i]);
    sb_str(&line, "\n");
    sb_emit(&line, print);

    sb_reset(&line);
    sb_str(&line, "CPU tick      : A=");
    sb_num(&line, threads[0].cpu_ticks);
    sb_str(&line, ", B=");
    sb_num(&line, threads[1].cpu_ticks);
    sb_str(&line, "\n");
    sb_emit(&line, print);

    sb_reset(&line);
    sb_str(&line, "Context switch: A=");
    sb_num(&line, threads[0].switches);
    sb_str(&line, ", B=");
    sb_num(&line, threads[1].switches);
    sb_str(&line, " (total ");
    sb_num(&line, threads[0].switches + threads[1].switches);
    sb_str(&line, ")\n");
    sb_emit(&line, print);

    sb_reset(&line);
    sb_str(&line, "Status akhir  : A=");
    sb_str(&line, state_name(threads[0].state));
    sb_str(&line, ", B=");
    sb_str(&line, state_name(threads[1].state));
    sb_str(&line, "\n");
    sb_emit(&line, print);

    sb_reset(&line);
    sb_str(&line, passed
                       ? "HASIL: LULUS - giliran bergantian otomatis via IRQ0 + iret.\n"
                       : "HASIL: GAGAL - jejak/switch tidak sesuai Round Robin.\n");
    sb_emit(&line, print);
}
