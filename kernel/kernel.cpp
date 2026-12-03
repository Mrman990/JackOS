#include <stdint.h>
#include "memori_menejeman/kmalloc.hpp"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

// ============================================================
// PORT I/O
// ============================================================

static inline u8 inb(u16 port)
{
    u8 r;
    __asm__ __volatile__("inb %1, %0" : "=a"(r) : "Nd"(port));
    return r;
}

static inline void outb(u16 port, u8 val)
{
    __asm__ __volatile__("outb %0, %1" : : "a"(val), "Nd"(port));
}

// Matikan blink pada VGA attribute controller agar bit 7 atribut warna
// menjadi intensitas background. Dengan begini background merah terang
// (0xC0 = latar merah terang, teks hitam) bisa dipakai dan warnanya
// sama dengan merah terang pada logo.
static void vgaDisableBlink()
{
    inb(0x3DA); // reset flip-flop attribute controller
    outb(0x3C0, 0x10);
    u8 mode = inb(0x3C1);

    mode = (u8)(mode & ~0x08); // bit 3 = blink enable

    inb(0x3DA);
    outb(0x3C0, 0x10);
    outb(0x3C0, mode);

    // Aktifkan kembali output video (PAS = 1).
    inb(0x3DA);
    outb(0x3C0, 0x20);
}

// ============================================================
// STRING HELPER
// ============================================================

static bool strEqual(const char *a, const char *b)
{
    while (*a && *b)
    {
        if (*a != *b)
            return false;

        a++;
        b++;
    }

    return *a == *b;
}

static bool startsWith(const char *s, const char *prefix)
{
    while (*prefix)
    {
        if (*s != *prefix)
            return false;

        s++;
        prefix++;
    }

    return true;
}

// ============================================================
// COLOR
// ============================================================

#define CLR_RED 0x0C
#define CLR_WHITE 0x0F
#define CLR_POLE 0x08
#define CLR_MENU_SELECTED 0xC0 // teks hitam di atas latar merah terang
#define CH_BLOCK 0xDB

// ============================================================
// VGA CONSOLE
// ============================================================

class VGAConsole
{
private:
    int row = 0;
    int col = 0;
    u8 color;
    int scrollCount = 0; // jumlah scroll layar (dipakai fitur scroll log)

    // Riwayat baris yang sudah terdorong keluar dari layar (untuk scrollback).
    static const int HISTORY_MAX = 300;
    u16 history[HISTORY_MAX * 80];
    int historyCount = 0;

    static volatile u8 *vga()
    {
        return (volatile u8 *)0xb8000;
    }

    void updateCursor()
    {
        u16 pos = row * 80 + col;

        outb(0x3D4, 0x0F);
        outb(0x3D5, (u8)(pos & 0xFF));

        outb(0x3D4, 0x0E);
        outb(0x3D5, (u8)((pos >> 8) & 0xFF));
    }

    void scroll()
    {
        // Simpan baris paling atas ke riwayat sebelum hilang dari layar.
        if (historyCount == HISTORY_MAX)
        {
            for (int i = 0; i < (HISTORY_MAX - 1) * 80; i++)
                history[i] = history[i + 80];

            historyCount--;
        }

        for (int c = 0; c < 80; c++)
        {
            history[historyCount * 80 + c] =
                (u16)vga()[c * 2] | ((u16)vga()[c * 2 + 1] << 8);
        }

        historyCount++;

        for (int r = 1; r < 25; r++)
        {
            for (int c = 0; c < 80 * 2; c++)
            {
                vga()[(r - 1) * 80 * 2 + c] =
                    vga()[r * 80 * 2 + c];
            }
        }

        for (int c = 0; c < 80; c++)
        {
            vga()[24 * 80 * 2 + c * 2] = ' ';
            vga()[24 * 80 * 2 + c * 2 + 1] = 0x07;
        }

        row = 24;
        scrollCount++;
    }

public:
    VGAConsole() : color(0x07) {}

    void setColor(u8 c)
    {
        color = c;
    }

    int scrolls() const
    {
        return scrollCount;
    }

    int historyRows() const
    {
        return historyCount;
    }

    u16 historyCell(int r, int c) const
    {
        return history[r * 80 + c];
    }

    u16 cellAt(int r, int c) const
    {
        int o = (r * 80 + c) * 2;
        return (u16)vga()[o] | ((u16)vga()[o + 1] << 8);
    }

    void setCell(int r, int c, u16 v)
    {
        int o = (r * 80 + c) * 2;
        vga()[o] = (u8)(v & 0xFF);
        vga()[o + 1] = (u8)(v >> 8);
    }

    void clear()
    {
        historyCount = 0;

        for (int i = 0; i < 80 * 25 * 2; i += 2)
        {
            vga()[i] = ' ';
            vga()[i + 1] = 0x07;
        }

        row = 0;
        col = 0;

        updateCursor();
    }

    void setCursor(int r, int c)
    {
        row = r;
        col = c;

        updateCursor();
    }

    void writeAt(int r, int c, const char *str, u8 clr)
    {
        if (r < 0 || r >= 25 || c < 0 || c >= 80)
            return;

        int offset = (r * 80 + c) * 2;

        for (int i = 0; str[i] != '\0' && c + i < 80; i++)
        {
            vga()[offset] = str[i];
            vga()[offset + 1] = clr;
            offset += 2;
        }
    }

    void putCell(int r, int c, u8 ch, u8 clr)
    {
        if (r < 0 || r >= 25 || c < 0 || c >= 80)
            return;

        int offset = (r * 80 + c) * 2;

        vga()[offset] = ch;
        vga()[offset + 1] = clr;
    }

    void putChar(char ch)
    {
        if (ch == '\n')
        {
            col = 0;
            row++;
        }
        else if (ch == '\b')
        {
            if (col > 0)
            {
                col--;

                int off = (row * 80 + col) * 2;

                vga()[off] = ' ';
                vga()[off + 1] = color;
            }
        }
        else
        {
            int off = (row * 80 + col) * 2;

            vga()[off] = ch;
            vga()[off + 1] = color;

            col++;

            if (col >= 80)
            {
                col = 0;
                row++;
            }
        }

        if (row >= 25)
            scroll();

        updateCursor();
    }

    void print(const char *str, u8 clr)
    {
        u8 old = color;
        color = clr;

        for (int i = 0; str[i] != '\0'; i++)
            putChar(str[i]);

        color = old;
    }

    void print(const char *str)
    {
        print(str, color);
    }
};
// ============================================================
// PS/2 MOUSE
// ============================================================

class PS2Mouse
{
private:
    u8 packet[4];
    int packetIndex;
    int packetSize;
    int scrollValue;
    bool initialized;

    static bool waitInputClear()
    {
        for (volatile u32 i = 0; i < 1000000; i++)
        {
            if (!(inb(0x64) & 0x02))
                return true;
        }

        return false;
    }

    static bool waitOutput(bool mouseSource, u8 *value)
    {
        if (value == nullptr)
            return false;

        for (volatile u32 i = 0; i < 1000000; i++)
        {
            u8 status = inb(0x64);

            if (status & 0x01)
            {
                u8 data = inb(0x60);
                bool fromMouse = (status & 0x20) != 0;

                if (fromMouse == mouseSource)
                {
                    *value = data;
                    return true;
                }
            }
        }

        return false;
    }

    static bool sendMouseCommand(u8 command)
    {
        for (int attempt = 0; attempt < 3; attempt++)
        {
            if (!waitInputClear())
                return false;

            outb(0x64, 0xD4);

            if (!waitInputClear())
                return false;

            outb(0x60, command);

            u8 response;

            if (!waitOutput(true, &response))
                return false;

            if (response == 0xFA)
                return true;

            if (response != 0xFE)
                return false;
        }

        return false;
    }

public:
    PS2Mouse()
        : packetIndex(0),
          packetSize(3),
          scrollValue(0),
          initialized(false)
    {
        for (int i = 0; i < 4; i++)
            packet[i] = 0;
    }

    bool init()
    {
        initialized = false;
        packetIndex = 0;
        scrollValue = 0;

        // Aktifkan perangkat mouse tambahan.
        if (!waitInputClear())
            return false;

        outb(0x64, 0xA8);

        // Baca konfigurasi controller.
        if (!waitInputClear())
            return false;

        outb(0x64, 0x20);

        u8 config;

        if (!waitOutput(false, &config))
            return false;

        // Aktifkan clock mouse dan gunakan polling.
        config &= ~(1 << 5);
        config &= ~(1 << 1);

        if (!waitInputClear())
            return false;

        outb(0x64, 0x60);

        if (!waitInputClear())
            return false;

        outb(0x60, config);

        // Atur perangkat mouse.
        if (!sendMouseCommand(0xF5))
            return false;

        if (!sendMouseCommand(0xF6))
            return false;

        // Aktifkan mode IntelliMouse.
        if (!sendMouseCommand(0xF3) ||
            !sendMouseCommand(200))
            return false;

        if (!sendMouseCommand(0xF3) ||
            !sendMouseCommand(100))
            return false;

        if (!sendMouseCommand(0xF3) ||
            !sendMouseCommand(80))
            return false;

        // Periksa identitas mouse.
        if (!sendMouseCommand(0xF2))
            return false;

        u8 id;

        if (!waitOutput(true, &id))
            return false;

        packetSize = (id == 3 || id == 4) ? 4 : 3;

        // Aktifkan pengiriman data mouse.
        if (!sendMouseCommand(0xF4))
            return false;

        initialized = true;
        return true;
    }

    void processByte(u8 data)
    {
        if (!initialized)
            return;

        // Awal paket mouse harus memiliki bit sinkronisasi.
        if (packetIndex == 0 && !(data & 0x08))
            return;

        packet[packetIndex++] = data;

        if (packetIndex < packetSize)
            return;

        packetIndex = 0;

        // Ambil informasi scroll dari byte keempat.
        if (packetSize == 4)
        {
            int wheel = packet[3] & 0x0F;

            // Konversi signed 4-bit menjadi bilangan negatif/positif.
            if (wheel & 0x08)
                wheel -= 16;

            scrollValue += wheel;

            // Batasi akumulasi scroll.
            if (scrollValue > 120)
                scrollValue = 120;

            if (scrollValue < -120)
                scrollValue = -120;
        }
    }

    bool takeScroll(int *delta)
    {
        if (delta == nullptr || !initialized ||
            packetSize != 4 || scrollValue == 0)
            return false;

        *delta = scrollValue;
        scrollValue = 0;

        return true;
    }

    bool wheelSupported() const
    {
        return initialized && packetSize == 4;
    }
};

static PS2Mouse ps2Mouse;
// ============================================================
// KEYBOARD
// ============================================================

static const char scanNormal[58] = {
    0, 27, '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,
    'a', 's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\',
    'z', 'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0, '*', 0, ' '};

static const char scanShift[58] = {
    0, 27, '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b', '\t',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n', 0,
    'A', 'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|',
    'Z', 'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0, '*', 0, ' '};

class Keyboard
{
private:
    bool shift;
    bool caps;
    bool extended;
    int arrowPending;      // panah bawah = +1, panah atas = -1
    int horizontalPending; // panah kanan = +1, panah kiri = -1

public:
    Keyboard() : shift(false), caps(false), extended(false),
                 arrowPending(0), horizontalPending(0) {}

    // Mengambil jumlah tekanan panah atas/bawah sejak pemanggilan terakhir.
    bool takeArrow(int *delta)
    {
        if (delta == nullptr || arrowPending == 0)
            return false;

        *delta = arrowPending;
        arrowPending = 0;

        return true;
    }

    // Mengambil jumlah tekanan panah kiri/kanan sejak pemanggilan terakhir.
    bool takeHorizontal(int *delta)
    {
        if (delta == nullptr || horizontalPending == 0)
            return false;

        *delta = horizontalPending;
        horizontalPending = 0;

        return true;
    }

    // Status tombol Shift (dipakai untuk scroll horizontal dengan roda mouse).
    bool shiftHeld() const
    {
        return shift;
    }

    // Membuang sisa panah dari layar sebelumnya agar tidak menggeser
    // pilihan saat menu baru dibuka.
    void clearArrows()
    {
        arrowPending = 0;
        horizontalPending = 0;
    }

    bool tryGetChar(char *out)
    {
        if (out == nullptr)
            return false;

        while (true)
        {
            u8 status = inb(0x64);

            if (!(status & 0x01))
                break;

            u8 sc = inb(0x60);

            // Data berasal dari mouse.
            if (status & 0x20)
            {
                ps2Mouse.processByte(sc);
                continue;
            }

            // Data berasal dari keyboard.
            if (sc == 0xE0)
            {
                extended = true;
                continue;
            }

            if (extended)
            {
                extended = false;

                // Panah dicatat untuk fitur scroll / geser layar.
                // Tombol lain yang diawali 0xE0 tetap diabaikan.
                if (sc == 0x48)
                    arrowPending--;
                else if (sc == 0x50)
                    arrowPending++;
                else if (sc == 0x4B)
                    horizontalPending--;
                else if (sc == 0x4D)
                    horizontalPending++;

                continue;
            }

            if (sc == 0x2A || sc == 0x36)
            {
                shift = true;
                continue;
            }

            if (sc == 0xAA || sc == 0xB6)
            {
                shift = false;
                continue;
            }

            if (sc == 0x3A)
            {
                caps = !caps;
                continue;
            }

            if (sc & 0x80)
                continue;

            if (sc >= 58)
                continue;

            char ch = shift ? scanShift[sc] : scanNormal[sc];

            if (caps)
            {
                if (ch >= 'a' && ch <= 'z')
                    ch = ch - 'a' + 'A';
                else if (ch >= 'A' && ch <= 'Z')
                    ch = ch - 'A' + 'a';
            }

            if (ch != 0)
            {
                *out = ch;
                return true;
            }
        }

        return false;
    }

    char getChar()
    {
        char ch;

        while (!tryGetChar(&ch))
        {
        }

        return ch;
    }
};

// ============================================================
// GLOBAL OBJECT
// ============================================================

static VGAConsole console;
static Keyboard keyboard;

enum StorageMonitorState
{
    STORAGE_MONITOR_TERMINATED,
    STORAGE_MONITOR_READY,
    STORAGE_MONITOR_RUNNING
};
// ============================================================
// SHELL MONITOR STATE
// ============================================================

enum ShellMonitorState
{
    SHELL_MONITOR_NEW,
    SHELL_MONITOR_READY,
    SHELL_MONITOR_RUNNING,
    SHELL_MONITOR_WAITING,
    SHELL_MONITOR_TERMINATED
};

static ShellMonitorState shellMonitorState =
    SHELL_MONITOR_TERMINATED;

// Deklarasi fungsi pengubah status Shell.
static void shellMonitorSetState(ShellMonitorState state);

static StorageMonitorState storageMonitorState =
    STORAGE_MONITOR_TERMINATED;

static void componentMonitorRefresh();
static void componentMonitorVisualDelay();
static void storageMonitorVisualDelay();
// ============================================================
// KERNEL MODULES
// ============================================================

#include "process/process.h"
#include "process/mutex.h"
#include "process/preempt.h"

#include "Protection/protection.h"
#include "ramdisk/ramdisk.h"
#include "driver/ata.h"
#include "ramdisk/storage.h"
#include "Protection/syscall.h"
#include "ramdisk/ramdisk_cmd.h"

static void printResult(const char *message, bool success);

#include "Protection/protection_cmd.h"
#include "driver/driver.h"
#include "driver/sys_io.h"
#include "aplikasi/stok_app.h"

static void componentMonitorWriteStatus(int row, const char *status)
{
    // Bersihkan area status terlebih dahulu.
    for (int col = 62; col < 79; col++)
    {
        console.putCell(row, col, ' ', CLR_WHITE);
    }

    console.writeAt(row, 62, status, CLR_WHITE);
}

static void componentMonitorRefresh()
{
    // Status Kernel
    console.writeAt(3, 42, "KERNEL", CLR_WHITE);
    componentMonitorWriteStatus(3, "RUNNING");

    // Status Inventory
    console.writeAt(4, 42, "INVENTORY", CLR_WHITE);

    if (stokAppAktif)
        componentMonitorWriteStatus(4, "RUNNING");
    else
        componentMonitorWriteStatus(4, "TERMINATED");

    // Status Storage
    console.writeAt(5, 42, "STORAGE", CLR_WHITE);

    switch (storageMonitorState)
    {
    case STORAGE_MONITOR_TERMINATED:
        componentMonitorWriteStatus(5, "TERMINATED");
        break;

    case STORAGE_MONITOR_READY:
        componentMonitorWriteStatus(5, "READY");
        break;

    case STORAGE_MONITOR_RUNNING:
        componentMonitorWriteStatus(5, "RUNNING");
        break;
    }
    console.writeAt(6, 42, "SHELL", CLR_WHITE);

    switch (shellMonitorState)
    {
    case SHELL_MONITOR_NEW:
        componentMonitorWriteStatus(6, "NEW");
        break;

    case SHELL_MONITOR_READY:
        componentMonitorWriteStatus(6, "READY");
        break;

    case SHELL_MONITOR_RUNNING:
        componentMonitorWriteStatus(6, "RUNNING");
        break;

    case SHELL_MONITOR_WAITING:
        componentMonitorWriteStatus(6, "WAITING");
        break;

    case SHELL_MONITOR_TERMINATED:
        componentMonitorWriteStatus(6, "TERMINATED");
        break;
    }
}

static void componentMonitorVisualDelay()
{
    volatile unsigned int i;

    for (i = 0; i < 10000000U; i++)
    {
        // Visual delay
    }
}
static void storageMonitorVisualDelay()
{
    volatile unsigned int i;

    for (i = 0; i < 100000000U; i++)
    {
        // Visual delay Storage
    }
}
// ============================================================
// SHELL STATUS CONTROLLER
// ============================================================

static void shellMonitorSetState(ShellMonitorState state)
{
    // Tidak melakukan perubahan jika status sama.
    if (shellMonitorState == state)
        return;

    // Perbarui status Shell.
    shellMonitorState = state;

    // Perbarui tampilan Thread Monitor.
    componentMonitorRefresh();

    // Jeda visual agar perubahan terlihat.
    componentMonitorVisualDelay();
}
// ============================================================
// PRINT NUMBER
// ============================================================

static void printNum(u32 v, u8 clr)
{
    char buf[12];
    int i = 11;

    buf[i] = '\0';

    if (v == 0)
        buf[--i] = '0';

    while (v > 0)
    {
        buf[--i] = (char)('0' + v % 10);
        v /= 10;
    }

    console.print(&buf[i], clr);
}

static void printResult(const char *message, bool success)
{
    console.print(message, CLR_WHITE);

    console.print(
        success ? " : OK\n" : " : GAGAL\n",
        success ? CLR_WHITE : CLR_RED);
}

// ============================================================
// INDIKATOR SCROLL (kanan bawah, merah)
// ============================================================

// Menyusun teks tanpa sprintf (freestanding).
static int hintAppendStr(char *buf, int pos, const char *s)
{
    while (*s != '\0' && pos < 63)
        buf[pos++] = *s++;

    buf[pos] = '\0';
    return pos;
}

static int hintAppendNum(char *buf, int pos, int value)
{
    char tmp[12];
    int n = 0;

    if (value == 0)
        tmp[n++] = '0';
    else
    {
        while (value > 0)
        {
            tmp[n++] = (char)('0' + (value % 10));
            value /= 10;
        }
    }

    while (n > 0 && pos < 63)
        buf[pos++] = tmp[--n];

    buf[pos] = '\0';
    return pos;
}

// Semua petunjuk scroll digambar rata kanan di baris paling bawah
// dengan warna merah yang konsisten.
static void drawScrollHintRight(const char *text)
{
    int len = 0;

    while (text[len] != '\0')
        len++;

    int start = 80 - len;

    if (start < 36)
        start = 36;

    for (int c = 36; c < 80; c++)
        console.putCell(24, c, ' ', CLR_WHITE);

    console.writeAt(24, start, text, CLR_RED);
}

// ============================================================
// HASIL PREEMPTIVE: BUFFER + GESER HORIZONTAL
// ============================================================

#define PREEMPT_REPORT_LINES 64
#define PREEMPT_REPORT_COLS 256

static char preemptReport[PREEMPT_REPORT_LINES][PREEMPT_REPORT_COLS];
static int preemptReportCount = 0;
static int preemptReportMaxLen = 0;

static void preemptReportReset()
{
    preemptReportCount = 0;
    preemptReportMaxLen = 0;
}

static void preemptReportAddLine(const char *text, int len)
{
    if (preemptReportCount >= PREEMPT_REPORT_LINES)
        return;

    if (len > PREEMPT_REPORT_COLS - 1)
        len = PREEMPT_REPORT_COLS - 1;

    for (int i = 0; i < len; i++)
        preemptReport[preemptReportCount][i] = text[i];

    preemptReport[preemptReportCount][len] = '\0';

    if (len > preemptReportMaxLen)
        preemptReportMaxLen = len;

    preemptReportCount++;
}

// Simpan keluaran preemptive per baris, tanpa memotong di kolom 80,
// supaya nanti bisa digeser ke samping saat ditampilkan.
static void printPreempt(const char *text)
{
    if (text == nullptr)
        return;

    int start = 0;

    for (int i = 0;; i++)
    {
        if (text[i] == '\0')
        {
            if (i > start)
                preemptReportAddLine(&text[start], i - start);

            break;
        }

        if (text[i] == '\n')
        {
            preemptReportAddLine(&text[start], i - start);
            start = i + 1;
        }
    }
}

static void preemptReportDraw(int offsetX, int offsetY)
{
    console.clear();

    console.writeAt(
        0, 0,
        "========== HASIL PENJADWALAN CPU ==========",
        CLR_RED);

    for (int row = 0; row < 23; row++)
    {
        int index = offsetY + row;

        if (index >= preemptReportCount)
            break;

        const char *line = preemptReport[index];
        int len = 0;

        while (line[len] != '\0')
            len++;

        if (offsetX < len)
        {
            // writeAt otomatis memotong di kolom 80; sisanya bisa
            // dilihat dengan menggeser offset horizontal.
            console.writeAt(1 + row, 0, line + offsetX, CLR_WHITE);
        }
    }

    int lastRow = offsetY + 22;

    if (lastRow >= preemptReportCount)
        lastRow = preemptReportCount - 1;

    char hint[64];
    int pos = 0;

    pos = hintAppendStr(hint, pos, "BARIS ");
    pos = hintAppendNum(hint, pos, offsetY + 1);
    pos = hintAppendStr(hint, pos, "-");
    pos = hintAppendNum(hint, pos, lastRow + 1);
    pos = hintAppendStr(hint, pos, "/");
    pos = hintAppendNum(hint, pos, preemptReportCount);
    pos = hintAppendStr(hint, pos, "  [roda; Shift=samping]");

    drawScrollHintRight(hint);
}

// Tampilkan hasil dengan jendela 80 kolom yang bisa digeser kiri/kanan
// dan atas/bawah (untuk melihat rincian proses eksekusi yang panjang).
static void preemptReportShow()
{
    int maxOffsetX = preemptReportMaxLen > 80
                         ? preemptReportMaxLen - 80
                         : 0;
    int maxOffsetY = preemptReportCount > 23
                         ? preemptReportCount - 23
                         : 0;
    int offsetX = 0;
    int offsetY = 0;

    keyboard.clearArrows();
    preemptReportDraw(offsetX, offsetY);

    while (true)
    {
        // Roda mouse: arah dibalik sesuai permintaan.
        // Shift + roda mouse = geser horizontal (kiri/kanan).
        int wheel = 0;

        if (ps2Mouse.takeScroll(&wheel))
        {
            if (keyboard.shiftHeld())
            {
                int next = offsetX + wheel;

                if (next < 0)
                    next = 0;

                if (next > maxOffsetX)
                    next = maxOffsetX;

                if (next != offsetX)
                {
                    offsetX = next;
                    preemptReportDraw(offsetX, offsetY);
                }
            }
            else
            {
                int next = offsetY + wheel;

                if (next < 0)
                    next = 0;

                if (next > maxOffsetY)
                    next = maxOffsetY;

                if (next != offsetY)
                {
                    offsetY = next;
                    preemptReportDraw(offsetX, offsetY);
                }
            }
        }

        int delta = 0;

        if (keyboard.takeHorizontal(&delta))
        {
            int next = offsetX + delta;

            if (next < 0)
                next = 0;

            if (next > maxOffsetX)
                next = maxOffsetX;

            if (next != offsetX)
            {
                offsetX = next;
                preemptReportDraw(offsetX, offsetY);
            }
        }

        delta = 0;

        if (keyboard.takeArrow(&delta))
        {
            int next = offsetY + delta;

            if (next < 0)
                next = 0;

            if (next > maxOffsetY)
                next = maxOffsetY;

            if (next != offsetY)
            {
                offsetY = next;
                preemptReportDraw(offsetX, offsetY);
            }
        }

        char ch = 0;

        if (keyboard.tryGetChar(&ch))
        {
            if (ch == '\n' || ch == 27)
                return;
        }
    }
}

// ============================================================
// THREAD AND SYNCHRONIZATION LOGGER
// ============================================================

static bool syncMonitorAktif = false;
static int syncLogRow = 15;
static int threadLogRow = 3;

static void writeNumberAt(int row, int col, int number, u8 clr);

static void logThreadState(
    const thread_t *t,
    thread_state_t from,
    thread_state_t to)
{
    if (t == nullptr)
        return;

    if (threadLogRow >= 12)
        threadLogRow = 3;

    for (int c = 42; c < 80; c++)
        console.putCell(threadLogRow, c, ' ', CLR_WHITE);

    console.writeAt(threadLogRow, 42, "T", CLR_WHITE);
    writeNumberAt(threadLogRow, 43, t->tid, CLR_WHITE);
    console.writeAt(threadLogRow, 47, t->name, CLR_WHITE);

    if (from == to)
    {
        console.writeAt(
            threadLogRow, 68,
            thread_state_name(to), CLR_WHITE);
    }
    else
    {
        console.writeAt(
            threadLogRow, 60,
            thread_state_name(from), CLR_WHITE);

        console.writeAt(threadLogRow, 68, ">", CLR_WHITE);

        console.writeAt(
            threadLogRow, 70,
            thread_state_name(to), CLR_WHITE);
    }

    threadLogRow++;
}

static void writeNumberAt(int row, int col, int number, u8 clr)
{
    char digits[10];
    int count = 0;

    if (number == 0)
    {
        console.putCell(row, col, '0', clr);
        return;
    }

    while (number > 0 && count < 10)
    {
        digits[count++] = '0' + (number % 10);
        number /= 10;
    }

    for (int i = 0; i < count; i++)
    {
        console.putCell(
            row,
            col + i,
            digits[count - 1 - i],
            clr);
    }
}

// ------------------------------------------------------------
// LOG MONITOR SYNCHRONIZATION TEST (bisa di-scroll)
// ------------------------------------------------------------
// Semua kejadian disimpan di buffer. Baris yang muat di panel tetap
// digambar langsung seperti biasa; sisanya bisa dilihat dengan scroll
// setelah pengujian selesai.

#define SYNC_LOG_MAX 64
#define SYNC_LOG_FIRST_ROW 3
#define SYNC_LOG_VISIBLE 21

struct SyncLogEntry
{
    bool isMutex;
    u32 tid;
    const char *name;
    thread_state_t from;
    thread_state_t to;
    mutex_event_t mutexEvent;
};

static SyncLogEntry syncLog[SYNC_LOG_MAX];
static int syncLogCount = 0;
static int syncLogScrollBase = 0;

// Menggambar satu baris log di baris layar `row`.
static void syncDrawEntry(int row, const SyncLogEntry &e)
{
    for (int c = 42; c < 80; c++)
        console.putCell(row, c, ' ', CLR_WHITE);

    if (e.isMutex)
    {
        console.writeAt(row, 42, "[MUTEX]", CLR_RED);

        if (e.mutexEvent == MUTEX_EVENT_WAIT)
            console.writeAt(row, 51, "WAIT", CLR_WHITE);
        else if (e.mutexEvent == MUTEX_EVENT_LOCK)
            console.writeAt(row, 51, "LOCK", CLR_WHITE);
        else if (e.mutexEvent == MUTEX_EVENT_UNLOCK)
            console.writeAt(row, 51, "UNLOCK", CLR_WHITE);

        return;
    }

    console.writeAt(row, 42, "T", CLR_WHITE);
    writeNumberAt(row, 43, (int)e.tid, CLR_WHITE);
    console.writeAt(row, 47, e.name, CLR_WHITE);

    if (e.from == e.to)
    {
        console.writeAt(
            row, 70,
            thread_state_name(e.to), CLR_WHITE);
    }
    else
    {
        console.writeAt(
            row, 60,
            thread_state_name(e.from), CLR_WHITE);

        console.putCell(row, 68, '>', CLR_WHITE);

        console.writeAt(
            row, 70,
            thread_state_name(e.to), CLR_WHITE);
    }
}

// Simpan ke buffer, lalu gambar langsung selama masih ada tempat.
static void syncLogAdd(const SyncLogEntry &e)
{
    if (syncLogCount == 0)
        syncLogScrollBase = console.scrolls();

    if (syncLogCount < SYNC_LOG_MAX)
        syncLog[syncLogCount++] = e;

    if (syncLogRow >= 24)
        return;

    syncDrawEntry(syncLogRow, e);
    syncLogRow++;
}

static void logSyncThreadState(
    const thread_t *t,
    thread_state_t from,
    thread_state_t to)
{
    if (!syncMonitorAktif || t == nullptr)
        return;

    SyncLogEntry e;
    e.isMutex = false;
    e.tid = t->tid;
    e.name = t->name;
    e.from = from;
    e.to = to;
    e.mutexEvent = MUTEX_EVENT_WAIT;

    syncLogAdd(e);
}

static void logMutexEvent(mutex_event_t event)
{
    if (!syncMonitorAktif)
        return;

    SyncLogEntry e;
    e.isMutex = true;
    e.tid = 0;
    e.name = "";
    e.from = THREAD_NEW;
    e.to = THREAD_NEW;
    e.mutexEvent = event;

    syncLogAdd(e);
}

// Menggambar ulang jendela log mulai dari entri ke-`offset`.
static void syncRenderWindow(int top, int rows, int offset)
{
    for (int i = 0; i < rows; i++)
    {
        int idx = offset + i;

        if (idx < syncLogCount)
        {
            syncDrawEntry(top + i, syncLog[idx]);
        }
        else
        {
            for (int c = 42; c < 80; c++)
                console.putCell(top + i, c, ' ', CLR_WHITE);
        }
    }
}

static int syncDigits(int n)
{
    int d = 1;

    while (n >= 10)
    {
        n /= 10;
        d++;
    }

    return d;
}

// Baris petunjuk di kanan bawah: "LOG 1-9/29  [W/S/panah/roda]".
static void syncDrawScrollStatus(int row, int offset, int rows)
{
    (void)row;

    int first = offset + 1;
    int last = offset + rows;

    char hint[64];
    int pos = 0;

    pos = hintAppendStr(hint, pos, "LOG ");
    pos = hintAppendNum(hint, pos, first);
    pos = hintAppendStr(hint, pos, "-");
    pos = hintAppendNum(hint, pos, last);
    pos = hintAppendStr(hint, pos, "/");
    pos = hintAppendNum(hint, pos, syncLogCount);
    pos = hintAppendStr(hint, pos, "  [W/S/panah/roda]");

    if (console.historyRows() > 0)
        pos = hintAppendStr(hint, pos, " L=layar");

    drawScrollHintRight(hint);
}

// Salinan layar saat pengujian selesai (untuk scrollback layar penuh).
static u16 syncLive[25 * 80];

// Menggambar 25 baris mulai dari baris virtual `top`
// (baris 0..riwayat-1 = riwayat, sesudahnya = layar terakhir).
static void syncRenderScreen(int top, int hist)
{
    for (int r = 0; r < 25; r++)
    {
        int v = top + r;

        for (int c = 0; c < 80; c++)
        {
            u16 cell;

            if (v < hist)
                cell = console.historyCell(v, c);
            else
                cell = syncLive[(v - hist) * 80 + c];

            console.setCell(r, c, cell);
        }
    }
}

static void syncDrawScreenHint(int top, int hist)
{
    char hint[64];
    int pos = 0;

    pos = hintAppendStr(hint, pos, "LAYAR ");
    pos = hintAppendNum(hint, pos, top + 1);
    pos = hintAppendStr(hint, pos, "/");
    pos = hintAppendNum(hint, pos, hist + 1);
    pos = hintAppendStr(hint, pos, "  [W/S/panah/roda] L=log");

    drawScrollHintRight(hint);
}

// Pengganti "tekan tombol apa saja": layar bisa di-scroll penuh (input dan
// hasil) dengan roda mouse, panah atas/bawah, atau W/S. Tombol L berpindah
// ke mode scroll panel log. Tombol lain berarti kembali.
static void syncWaitWithScroll()
{
    int hist = console.historyRows();

    if (hist == 0 && syncLogCount <= SYNC_LOG_VISIBLE)
    {
        drawScrollHintRight("Enter/ESC: kembali");
        keyboard.getChar();
        return;
    }

    for (int r = 0; r < 25; r++)
        for (int c = 0; c < 80; c++)
            syncLive[r * 80 + c] = console.cellAt(r, c);

    // Posisi panel log pada layar terakhir.
    int logTop = SYNC_LOG_FIRST_ROW - (console.scrolls() - syncLogScrollBase);
    int logRows = SYNC_LOG_VISIBLE;

    if (logTop < 0)
        logTop = 0;

    if (logTop + logRows > 25)
        logRows = 25 - logTop;

    bool logPossible = (logRows >= 1 && syncLogCount > logRows);
    int logMax = syncLogCount - logRows;
    int logOffset = 0;

    int top = hist;       // mode layar: mulai dari bawah (layar terakhir)
    bool logMode = false; // false = scroll layar, true = scroll panel log

    if (hist > 0)
        syncDrawScreenHint(top, hist);
    else if (logPossible)
    {
        logMode = true;
        syncDrawScrollStatus(logTop + logRows, logOffset, logRows);
    }

    while (true)
    {
        char ch = 0;
        bool pressed = keyboard.tryGetChar(&ch);

        int delta = 0;
        int part = 0;

        // Arah roda mouse dibalik (invers): putar ke atas = turun,
        // putar ke bawah = naik.
        if (ps2Mouse.takeScroll(&part))
            delta += part;

        if (keyboard.takeArrow(&part))
            delta += part;

        if (pressed)
        {
            if (ch == 'w' || ch == 'W')
                delta -= 1;
            else if (ch == 's' || ch == 'S')
                delta += 1;
            else if ((ch == 'l' || ch == 'L') && hist > 0 && logPossible)
            {
                logMode = !logMode;

                // Kembalikan layar terakhir, lalu gambar petunjuk mode baru.
                syncRenderScreen(hist, hist);

                if (logMode)
                {
                    syncRenderWindow(logTop, logRows, logOffset);
                    syncDrawScrollStatus(logTop + logRows, logOffset, logRows);
                }
                else
                {
                    top = hist;
                    syncDrawScreenHint(top, hist);
                }

                continue;
            }
            else
                return;
        }

        if (delta == 0)
            continue;

        if (logMode)
        {
            int next = logOffset + delta;

            if (next < 0)
                next = 0;

            if (next > logMax)
                next = logMax;

            if (next != logOffset)
            {
                logOffset = next;
                syncRenderWindow(logTop, logRows, logOffset);
                syncDrawScrollStatus(logTop + logRows, logOffset, logRows);
            }
        }
        else
        {
            int next = top + delta;

            if (next < 0)
                next = 0;

            if (next > hist)
                next = hist;

            if (next != top)
            {
                top = next;
                syncRenderScreen(top, hist);
                syncDrawScreenHint(top, hist);
            }
        }
    }
}

// Petunjuk scroll untuk tampilan layar penuh (tanpa panel log).
static void screenDrawWaitHint(int top, int hist)
{
    char hint[64];
    int pos = 0;

    if (hist == 0)
    {
        pos = hintAppendStr(hint, pos, "Enter/ESC: kembali");
    }
    else
    {
        pos = hintAppendStr(hint, pos, "LAYAR ");
        pos = hintAppendNum(hint, pos, top + 1);
        pos = hintAppendStr(hint, pos, "/");
        pos = hintAppendNum(hint, pos, hist + 1);
        pos = hintAppendStr(hint, pos, "  [W/S/panah/roda]");
    }

    drawScrollHintRight(hint);
}

// Menunggu tombol kembali, tetapi layar hasil bisa di-scroll ke atas
// memakai W/S, panah atas/bawah, atau roda mouse.
static void waitScreenWithScroll()
{
    int hist = console.historyRows();

    for (int r = 0; r < 25; r++)
        for (int c = 0; c < 80; c++)
            syncLive[r * 80 + c] = console.cellAt(r, c);

    int top = hist;

    syncRenderScreen(top, hist);
    screenDrawWaitHint(top, hist);

    while (true)
    {
        char ch = 0;
        bool pressed = keyboard.tryGetChar(&ch);

        int delta = 0;
        int part = 0;

        if (ps2Mouse.takeScroll(&part))
            delta += part;

        if (keyboard.takeArrow(&part))
            delta += part;

        if (pressed)
        {
            if (ch == 'w' || ch == 'W')
                delta -= 1;
            else if (ch == 's' || ch == 'S')
                delta += 1;
            else
                return;
        }

        if (delta == 0)
            continue;

        int next = top + delta;

        if (next < 0)
            next = 0;

        if (next > hist)
            next = hist;

        if (next != top)
        {
            top = next;
            syncRenderScreen(top, hist);
            screenDrawWaitHint(top, hist);
        }
    }
}

// ============================================================
// MEMORY MANAGEMENT
// ============================================================

static void showMem()
{
    u32 total = (u32)mem::total();
    u32 used = (u32)mem::used();
    u32 avail = (total >= used) ? (total - used) : 0;
    u32 pct = (total > 0) ? (used * 100) / total : 0;

    console.print("\n=== JACK OS RAM MONITOR ===\n", CLR_RED);

    int filled = (int)((pct * 20) / 100);
    if (used > 0 && filled == 0)
        filled = 1;
    console.print("Penggunaan: [", CLR_WHITE);
    for (int i = 0; i < 20; i++)
        console.print(i < filled ? "#" : "-", i < filled ? CLR_RED : CLR_WHITE);
    console.print("] ", CLR_WHITE);
    printNum(pct, CLR_WHITE);
    console.print("%\n", CLR_WHITE);

    console.print("Total Heap      : ", CLR_WHITE);
    printNum(total, CLR_WHITE);
    console.print(" bytes\n", CLR_WHITE);

    console.print("Memori Terpakai : ", CLR_WHITE);
    printNum(used, CLR_WHITE);
    console.print(" bytes\n", CLR_WHITE);

    console.print("Memori Tersedia : ", CLR_WHITE);
    printNum(avail, CLR_WHITE);
    console.print(" bytes\n", CLR_WHITE);

    console.print("Objek Barang    : ", CLR_WHITE);
    printNum(ramdisk.count(), CLR_WHITE);
    console.print(" item aktif\n", CLR_WHITE);
    console.print("==========================\n\n", CLR_RED);
}

static void runMemTest()
{
    console.print("=== MEMORY ALLOCATION TEST ===\n", CLR_RED);

    void *data = mem::alloc(1024);

    if (data != nullptr)
    {
        console.print("Alokasi 1024 byte berhasil.\n", CLR_WHITE);

        mem::free(data);

        console.print("Memori berhasil dibebaskan.\n", CLR_WHITE);
    }
    else
    {
        console.print("Alokasi memori gagal.\n", CLR_RED);
    }
}

// ============================================================
// DEMO KERNEL THREAD
// ============================================================

static void taskData()
{
    console.print("  [Data] menghitung stok barang...\n", CLR_WHITE);

    thread_sleep(2);

    console.print("  [Data] stok selesai dihitung.\n", CLR_WHITE);
}

static void taskMonitor()
{
    for (int i = 1; i <= 2; i++)
    {
        console.print("  [Monitor] cek sistem ke-", CLR_WHITE);
        printNum((u32)i, CLR_WHITE);
        console.print("\n", CLR_WHITE);

        yield();
    }
}

static void runDemo()
{
    console.print("=== DEMO KERNEL THREAD ===\n", CLR_RED);

    if (!create_thread("Data", taskData) ||
        !create_thread("Monitor", taskMonitor))
    {
        console.print(
            "Thread penuh (maksimal 10 thread).\n",
            CLR_RED);
        return;
    }

    scheduler_run();

    console.print("=== DEMO SELESAI ===\n", CLR_RED);
}
// ============================================================
// THREAD INFORMATION - FUNGSI PEMBANTU
// ============================================================

// Membandingkan dua nama thread.
static bool threadInfoNameEquals(const char *a, const char *b)
{
    if (a == nullptr || b == nullptr)
        return false;

    int i = 0;

    while (a[i] != '\0' && b[i] != '\0')
    {
        if (a[i] != b[i])
            return false;

        i++;
    }

    return a[i] == '\0' && b[i] == '\0';
}

// Mengambil status thread berdasarkan namanya.
static const char *threadInfoStatusOf(const char *name)
{
    for (int i = 0; i < thread_count(); i++)
    {
        thread_t *t = thread_at(i);

        if (t == nullptr || !t->in_use)
            continue;

        if (threadInfoNameEquals(t->name, name))
            return thread_state_name(t->state);
    }

    return "TERMINATED";
}

// Menampilkan satu baris informasi thread.
static void printThreadInfoRow(
    u32 id,
    const char *name,
    const char *status)
{
    printNum(id, CLR_WHITE);

    // ID dipadatkan menjadi 3 digit agar kolom tetap lurus
    // saat nomor mencapai 10 atau lebih.
    int idPadding = 0;

    if (id < 10)
        idPadding = 2;
    else if (id < 100)
        idPadding = 1;

    console.print("    ", CLR_WHITE);

    for (int i = 0; i < idPadding; i++)
        console.print(" ", CLR_WHITE);

    // Nama thread
    console.print(name, CLR_WHITE);

    // Menyesuaikan posisi kolom STATUS
    int nameLength = 0;

    while (name[nameLength] != '\0')
        nameLength++;

    int spaces = 16 - nameLength;

    if (spaces < 1)
        spaces = 1;

    for (int i = 0; i < spaces; i++)
        console.print(" ", CLR_WHITE);

    // Status thread
    console.print(status, CLR_WHITE);
    console.print("\n", CLR_WHITE);
}

// ============================================================
// SHOW THREADS
// ============================================================
static const char *shellMonitorStatusName()
{
    switch (shellMonitorState)
    {
    case SHELL_MONITOR_NEW:
        return "NEW";

    case SHELL_MONITOR_READY:
        return "READY";

    case SHELL_MONITOR_RUNNING:
        return "RUNNING";

    case SHELL_MONITOR_WAITING:
        return "WAITING";

    case SHELL_MONITOR_TERMINATED:
        return "TERMINATED";
    }

    return "UNKNOWN";
}

static void showThreads()
{
    console.print("ID     NAMA THREAD     STATUS\n", CLR_WHITE);
    console.print("-----------------------------------------\n", CLR_WHITE);

    u32 id = 1;

    // ========================================================
    // KERNEL
    // ========================================================

    printThreadInfoRow(
        id++,
        "KERNEL",
        "RUNNING");

    // ========================================================
    // INVENTORY
    // ========================================================

    printThreadInfoRow(
        id++,
        "INVENTORY",
        stokAppAktif ? "RUNNING" : "TERMINATED");

    // ========================================================
    // STORAGE
    // ========================================================

    const char *storageStatus = "TERMINATED";

    switch (storageMonitorState)
    {
    case STORAGE_MONITOR_TERMINATED:
        storageStatus = "TERMINATED";
        break;

    case STORAGE_MONITOR_READY:
        storageStatus = "READY";
        break;

    case STORAGE_MONITOR_RUNNING:
        storageStatus = "RUNNING";
        break;
    }

    printThreadInfoRow(
        id++,
        "STORAGE",
        storageStatus);
    // SHELL
    printThreadInfoRow(
        id++,
        "SHELL",
        shellMonitorStatusName());

    // ========================================================
    // PENJUALAN
    // ========================================================

    for (int i = 0; i < thread_count(); i++)
    {
        thread_t *t = thread_at(i);

        if (t == nullptr || !t->in_use)
            continue;

        // Thread yang sudah ditampilkan tidak perlu diulang.
        if (threadInfoNameEquals(t->name, "INVENTORY") ||
            threadInfoNameEquals(t->name, "Stok App") ||
            threadInfoNameEquals(t->name, "Penjualan") ||
            threadInfoNameEquals(t->name, "Restock"))
        {
            continue;
        }

        printThreadInfoRow(
            id++,
            t->name,
            thread_state_name(t->state));
    }

    console.print("-----------------------------------------\n", CLR_WHITE);
}
// ============================================================
// MUTEX DEMO
// ============================================================

static int stokBarang = 10;
static mutex_t stockMutex;

static void taskPenjualan()
{
    mutex_lock(&stockMutex);

    console.print("[Penjualan] Mengakses data stok...\n", CLR_WHITE);

    int stokSementara = stokBarang;
    yield();

    stokBarang = stokSementara - 2;

    console.print("[Penjualan] Berhasil mengurangi stok.\n", CLR_WHITE);

    mutex_unlock(&stockMutex);
}

static void taskRestock()
{
    mutex_lock(&stockMutex);

    console.print("[Restock] Mengakses data stok...\n", CLR_WHITE);

    int stokSementara = stokBarang;
    yield();

    stokBarang = stokSementara + 5;

    console.print("[Restock] Berhasil menambah stok.\n", CLR_WHITE);

    mutex_unlock(&stockMutex);
}

// ============================================================
// SYNCHRONIZATION TEST
// ============================================================

static int syncStok = 0;
static int syncPenjualan = 0;
static int syncRestock = 0;
static bool syncGunakanMutex = false;
static mutex_t syncMutex;

static int inputAngka(const char *pesan)
{
    console.print(pesan, CLR_WHITE);

    int angka = 0;
    int jumlahDigit = 0;

    while (true)
    {
        char ch = keyboard.getChar();

        if (ch == '\n')
            break;

        if (ch >= '0' && ch <= '9' && jumlahDigit < 5)
        {
            angka = angka * 10 + (ch - '0');
            jumlahDigit++;

            console.putChar(ch);
        }
    }

    console.print("\n", CLR_WHITE);

    return angka;
}

static void prosesSync(bool penjualan)
{
    if (syncGunakanMutex)
        mutex_lock(&syncMutex);

    if (penjualan)
        console.print("[Thread Penjualan] Mengakses stok...\n", CLR_WHITE);
    else
        console.print("[Thread Restock] Mengakses stok...\n", CLR_WHITE);

    int stokSementara = syncStok;

    yield();

    if (penjualan)
        syncStok = stokSementara - syncPenjualan;
    else
        syncStok = stokSementara + syncRestock;

    if (penjualan)
        console.print("[Thread Penjualan] Selesai.\n", CLR_WHITE);
    else
        console.print("[Thread Restock] Selesai.\n", CLR_WHITE);

    if (syncGunakanMutex)
        mutex_unlock(&syncMutex);
}

static void taskSyncPenjualan()
{
    prosesSync(true);
}

static void taskSyncRestock()
{
    prosesSync(false);
}

static int jalankanSyncTest(
    int stokAwal,
    int penjualan,
    int restock,
    bool gunakanMutex)
{
    syncStok = stokAwal;
    syncPenjualan = penjualan;
    syncRestock = restock;
    syncGunakanMutex = gunakanMutex;

    if (gunakanMutex)
        mutex_init(&syncMutex);

    if (gunakanMutex)
        console.print("\n=== PENGUJIAN DENGAN MUTEX ===\n", CLR_RED);
    else
        console.print("\n=== PENGUJIAN TANPA MUTEX ===\n", CLR_RED);

    if (!create_thread("Sync-Penjualan", taskSyncPenjualan))
    {
        console.print("Gagal membuat thread Penjualan.\n", CLR_RED);
        return -1;
    }

    if (!create_thread("Sync-Restock", taskSyncRestock))
    {
        console.print("Gagal membuat thread Restock.\n", CLR_RED);
        scheduler_run();
        return -1;
    }

    scheduler_run();

    console.print("Stok akhir: ", CLR_WHITE);
    printNum((u32)syncStok, CLR_WHITE);
    console.print("\n", CLR_WHITE);

    return syncStok;
}

static void runSynchronizationTest()
{
    console.clear();

    for (int r = 0; r < 25; r++)
        console.putCell(r, 39, '|', CLR_RED);

    console.writeAt(0, 42, "THREAD MONITOR", CLR_RED);
    console.writeAt(1, 42, "ID  NAMA THREAD    STATUS", CLR_WHITE);
    console.writeAt(0, 0, "SYNCHRONIZATION TEST", CLR_RED);

    console.setCursor(3, 0);

    int stokAwal = inputAngka("Stok awal        : ");
    int penjualan = inputAngka("Jumlah penjualan : ");
    int restock = inputAngka("Jumlah restock   : ");

    if (penjualan > stokAwal)
    {
        console.print("\nPenjualan melebihi stok awal!\n", CLR_RED);
        return;
    }

    syncLogRow = SYNC_LOG_FIRST_ROW;
    syncLogCount = 0;
    syncMonitorAktif = true;

    // Aktifkan pencatatan perubahan status thread.
    scheduler_set_logger(logSyncThreadState);

    console.print("\n=== TANPA MUTEX ===\n", CLR_RED);

    int hasilTanpaMutex =
        jalankanSyncTest(stokAwal, penjualan, restock, false);

    console.print("\n=== DENGAN MUTEX ===\n", CLR_RED);

    int hasilDenganMutex =
        jalankanSyncTest(stokAwal, penjualan, restock, true);

    // Matikan monitor setelah pengujian.
    syncMonitorAktif = false;
    scheduler_set_logger(0);

    if (hasilTanpaMutex < 0 || hasilDenganMutex < 0)
    {
        console.print("\nPengujian tidak selesai.\n", CLR_RED);
        return;
    }

    console.print("\n=== PERBANDINGAN ===\n", CLR_RED);

    console.print("Stok awal    : ", CLR_WHITE);
    printNum((u32)stokAwal, CLR_WHITE);

    console.print("\nTanpa Mutex  : ", CLR_WHITE);
    printNum((u32)hasilTanpaMutex, CLR_WHITE);

    console.print("\nDengan Mutex : ", CLR_WHITE);
    printNum((u32)hasilDenganMutex, CLR_WHITE);

    console.print("\n========================\n", CLR_RED);
}

// ============================================================
// COMMAND LINE
// ============================================================

static const char *PROMPT = "JACK_OS:> ";

static void runCommand(const char *cmd)
{
    if (cmd[0] == '\0')
        return;

    if (strEqual(cmd, "help") || strEqual(cmd, "mulai"))
    {
        console.print("Perintah yang tersedia:\n", CLR_RED);
        console.print("  help          - tampilkan bantuan ini\n");
        console.print("  clear         - bersihkan layar\n");
        console.print("  info          - informasi JACK_OS\n");
        console.print("  inventory     - jalankan thread inventory management\n");
        console.print("  demo          - demo 2 thread + perubahan status\n");
        console.print("  threads       - tampilkan daftar thread & status\n");
        console.print("  echo <teks>   - cetak teks\n");
        console.print("  reboot        - restart sistem\n");
    }
    else if (strEqual(cmd, "inventory"))
    {
        console.print("=== SIMULASI INVENTORY MANAGEMENT ===\n", CLR_RED);

        stokBarang = 10;
        mutex_init(&stockMutex);

        if (!create_thread("Penjualan", taskPenjualan) ||
            !create_thread("Restock", taskRestock))
        {
            console.print("Thread penuh (maksimal 10 thread).\n", CLR_RED);
            return;
        }

        scheduler_run();

        console.print("Stok akhir: ", CLR_WHITE);
        printNum((u32)stokBarang, CLR_WHITE);
        console.print("\n=== SIMULASI SELESAI ===\n", CLR_RED);
    }
    else if (strEqual(cmd, "demo"))
    {
        runDemo();
    }
    else if (strEqual(cmd, "threads"))
    {
        showThreads();
    }
    else if (strEqual(cmd, "clear"))
    {
        console.clear();
    }
    else if (strEqual(cmd, "info"))
    {
        console.print("JACK_OS v1.2 (Multithreaded)\n", CLR_RED);
        console.print("  Arsitektur : x86 32-bit (i686)\n");
        console.print("  Bahasa     : C++ freestanding + Assembly\n");
        console.print("  Fitur      : VGA, Keyboard, Thread & Scheduler\n");
    }
    else if (startsWith(cmd, "echo "))
    {
        console.print(cmd + 5);
        console.print("\n");
    }
    else if (strEqual(cmd, "reboot"))
    {
        console.print("Restarting...\n", CLR_RED);
        outb(0x64, 0xFE);

        while (true)
        {
        }
    }
    else
    {
        console.print("Perintah tidak dikenal: ", CLR_RED);
        console.print(cmd, CLR_RED);
        console.print("\n");
    }
}

// ============================================================
// MENU INPUT
// ============================================================

struct MenuItem
{
    const char *label;
    char key;
    u8 color;
};

// Menggambar satu baris menu. Hanya baris terpilih yang diberi panah
// merah di sebelah kiri; tidak memakai background agar tampilan bersih.
static void drawMenuItem(int row, int col, const MenuItem &item, bool selected)
{
    for (int c = col - 2; c < col + 42 && c < 80; c++)
    {
        if (c >= 0)
            console.putCell(row, c, ' ', CLR_WHITE);
    }

    if (selected)
        console.putCell(row, col - 2, '>', CLR_RED);

    console.writeAt(
        row, col,
        item.label,
        selected ? CLR_MENU_SELECTED : item.color);
}

// Navigasi menu dengan panah atas/bawah; Enter untuk memilih.
// selection dipakai agar posisi pilihan tetap sama saat menu digambar ulang.
static char pilihMenu(
    int firstRow,
    int col,
    const MenuItem *items,
    int count,
    int *selection)
{
    int sel = (selection != nullptr) ? *selection : 0;

    if (sel < 0 || sel >= count)
        sel = 0;

    keyboard.clearArrows();

    for (int i = 0; i < count; i++)
        drawMenuItem(firstRow + i, col, items[i], i == sel);

    while (true)
    {
        int delta = 0;
        int part = 0;

        // Roda mouse juga dapat memindahkan pilihan menu (arah invers).
        if (ps2Mouse.takeScroll(&part))
            delta += part;

        if (keyboard.takeArrow(&part))
            delta += part;

        if (delta != 0)
        {
            int prev = sel;

            sel = (sel + delta) % count;

            if (sel < 0)
                sel += count;

            if (sel != prev)
            {
                drawMenuItem(firstRow + prev, col, items[prev], false);
                drawMenuItem(firstRow + sel, col, items[sel], true);
            }
        }

        char ch = 0;

        if (keyboard.tryGetChar(&ch) && ch == '\n')
        {
            if (selection != nullptr)
                *selection = sel;

            return items[sel].key;
        }
    }
}

// Membaca angka desimal dari keyboard. Enter tanpa angka memakai default.
static int readDecimalInput(int minValue, int maxValue, int defaultValue)
{
    char buffer[8];
    int length = 0;

    while (true)
    {
        char ch = keyboard.getChar();

        if (ch == '\n')
            break;

        if (ch == '\b')
        {
            if (length > 0)
            {
                length--;
                console.putChar('\b');
            }

            continue;
        }

        if (ch >= '0' && ch <= '9' && length < (int)sizeof(buffer) - 1)
        {
            buffer[length++] = ch;
            console.putChar(ch);
        }
    }

    console.putChar('\n');

    if (length == 0)
        return defaultValue;

    int value = 0;

    for (int i = 0; i < length; i++)
        value = value * 10 + (buffer[i] - '0');

    if (value < minValue)
        return minValue;

    if (value > maxValue)
        return maxValue;

    return value;
}
// Meminta password (tampil sebagai *). Mengembalikan true bila benar.
static bool confirmPassword()
{
    const char PASSWORD[] = "jack123";

    char input[32];
    int length = 0;

    console.print("Password: ", CLR_WHITE);

    while (true)
    {
        char ch = keyboard.getChar();

        if (ch == '\n')
        {
            input[length] = '\0';
            break;
        }

        if (ch == '\b')
        {
            if (length > 0)
            {
                length--;
                input[length] = '\0';
                console.putChar('\b');
            }

            continue;
        }

        if (ch >= 32 && ch <= 126 && length < 31)
        {
            input[length] = ch;
            length++;
            console.putChar('*');
        }
    }

    console.putChar('\n');

    return strEqual(input, PASSWORD);
}

// Menghapus seluruh data RAMDisk dan menyimpannya (kosong) ke storage.
static void hapusStorage()
{
    console.clear();

    console.print("========== HAPUS STORAGE ==========\n", CLR_RED);
    console.print("Semua data barang di RAMDisk dan storage\n", CLR_WHITE);
    console.print("akan dihapus dan kembali ke 0.\n\n", CLR_WHITE);
    console.print("Masukkan password untuk konfirmasi.\n", CLR_WHITE);

    if (!confirmPassword())
    {
        console.print("\nPassword salah! Penghapusan dibatalkan.\n", CLR_RED);
        return;
    }

    ramdisk.reset();
    ramMonClear();

    StorageResult result = storage_save();

    if (result == STORAGE_OK)
    {
        console.print("\nStorage berhasil dihapus. Data kembali ke 0.\n", CLR_WHITE);
    }
    else if (result == STORAGE_ERR_NO_DISK)
    {
        console.print("\nRAMDisk dikosongkan, tetapi disk tidak ditemukan,\n", CLR_RED);
        console.print("jadi data di disk belum terhapus.\n", CLR_RED);
    }
    else
    {
        console.print("\nRAMDisk dikosongkan, tetapi gagal menulis ke disk.\n", CLR_RED);
    }
}

static bool kernelPassword()
{
    const char PASSWORD[] = "jack123";

    char input[32];
    int length = 0;

    console.clear();

    console.writeAt(
        3, 25,
        "====== KERNEL MODE SECURITY ======",
        CLR_RED);

    console.writeAt(
        7, 25,
        "Masukkan password untuk akses Kernel Mode:",
        CLR_WHITE);

    console.setCursor(9, 25);
    console.print("Password: ", CLR_WHITE);

    while (true)
    {
        char ch = keyboard.getChar();

        if (ch == '\n')
        {
            input[length] = '\0';
            break;
        }

        // Hapus karakter terakhir
        if (ch == '\b')
        {
            if (length > 0)
            {
                length--;
                input[length] = '\0';
                console.putChar('\b');
            }

            continue;
        }

        if (ch >= 32 && ch <= 126 && length < 31)
        {
            input[length] = ch;
            length++;
            console.putChar('*');
        }
    }

    console.print("\n\n", CLR_WHITE);

    if (strEqual(input, PASSWORD))
    {
        console.print(
            "Password benar! Akses diterima.\n",
            CLR_WHITE);

        console.print(
            "Tekan tombol apa saja untuk melanjutkan...",
            CLR_WHITE);

        keyboard.getChar();

        return true;
    }

    console.print(
        "Password salah! Akses ditolak.\n",
        CLR_RED);

    console.print(
        "Kembali ke Main Menu...",
        CLR_WHITE);

    keyboard.getChar();

    return false;
}

// ============================================================
// INVENTORY DASHBOARD
// ============================================================
static void showStokDashboard()
{
    console.clear();

    for (int r = 0; r < 25; r++)
        console.putCell(r, 39, '|', CLR_RED);

    console.writeAt(0, 2, "JACK OS - INVENTORY", CLR_RED);
    console.writeAt(1, 2, "==================", CLR_WHITE);

    console.writeAt(0, 42, "THREAD MONITOR", CLR_RED);
    console.writeAt(2, 42, "NAMA THREAD", CLR_WHITE);
    console.writeAt(2, 62, "STATUS", CLR_WHITE);

    threadLogRow = 3;
    syncLogRow = 15;

    componentMonitorRefresh();

    // Panel RAM monitor di bawah THREAD MONITOR.
    ramMonDraw();

    console.setCursor(2, 2);
}

// ============================================================
// BANNER JACK OS - FONT
// ============================================================

// Pola huruf 5 x 5 untuk tulisan JACK OS.
// Urutan: J, A, C, K, spasi, O, S.

static const char FONT[7][5][6] =
    {
        {"#####",
         "   # ",
         "   # ",
         "#  # ",
         " ##  "},
        {" ### ",
         "#   #",
         "#####",
         "#   #",
         "#   #"},
        {" ####",
         "#    ",
         "#    ",
         "#    ",
         " ####"},
        {"#   #",
         "#  # ",
         "###  ",
         "#  # ",
         "#   #"},
        {"     ",
         "     ",
         "     ",
         "     ",
         "     "},
        {" ### ",
         "#   #",
         "#   #",
         "#   #",
         " ### "},
        {" ####",
         "#    ",
         " ### ",
         "    #",
         "#### "}};

static void drawFlag(int top, int left, int phase)
{
    static const int wave[8] =
        {
            0, 1, 1, 1, 0, -1, -1, -1};

    // Bersihkan hanya area bendera dan tiang sebelum menggambar frame baru.
    // Area lain (logo, nama developer, menu) tidak ikut diubah.
    for (int r = top - 1; r <= top + 9; r++)
    {
        for (int c = left - 1; c <= left + 19; c++)
        {
            console.putCell(r, c, ' ', CLR_WHITE);
        }
    }

    // Tiang bendera
    for (int r = top - 1; r <= top + 9; r++)
    {
        console.putCell(r, left - 1, CH_BLOCK, CLR_POLE);
    }

    int p = phase & 7;

    // Bendera Merah Putih
    for (int x = 0; x < 20; x++)
    {
        for (int b = 0; b < 8; b++)
        {
            u8 clr = (b < 4) ? CLR_RED : CLR_WHITE;

            console.putCell(
                top + b + wave[(x + p) & 7],
                left + x,
                CH_BLOCK,
                clr);
        }
    }
}

// Jeda visual agar gelombang bendera bergerak pelan.
static void flagWaveDelay()
{
    volatile unsigned int i;

    for (i = 0; i < 20000000U; i++)
    {
    }
}

// ============================================================
// DRAW GLYPH
// ============================================================

static void drawGlyph(int glyph, int top, int left, u8 topClr, u8 bottomClr)
{
    if (glyph < 0 || glyph >= 7)
        return;

    for (int r = 0; r < 5; r++)
    {
        u8 clr = (r < 2) ? topClr : bottomClr;

        for (int c = 0; c < 5; c++)
        {
            if (FONT[glyph][r][c] == '#')
            {
                console.putCell(
                    top + r,
                    left + c,
                    CH_BLOCK,
                    clr);
            }
        }
    }
}

// ============================================================
// DRAW TITLE
// ============================================================

static void drawTitle(int top, int left, u8 topClr, u8 bottomClr)
{
    for (int glyph = 0; glyph < 7; glyph++)
    {
        drawGlyph(
            glyph,
            top,
            left + glyph * 6,
            topClr,
            bottomClr);
    }
}

// Membersihkan hanya area tulisan JACK OS, lalu menggambarnya dengan
// warna sesuai fase denyut. Area lain tidak ikut berubah.
static void drawTitlePulse(int top, int left, int pulse)
{
    static const u8 redPhase[8] =
        {
            CLR_RED, CLR_RED, 0x04, 0x04, 0x04, 0x04, CLR_RED, CLR_RED};

    static const u8 whitePhase[8] =
        {
            CLR_WHITE, CLR_WHITE, 0x07, 0x07, 0x08, 0x08, 0x07, 0x07};

    int p = pulse & 7;

    for (int r = top; r < top + 5; r++)
    {
        for (int c = left; c < left + 41; c++)
        {
            console.putCell(r, c, ' ', CLR_WHITE);
        }
    }

    drawTitle(top, left, redPhase[p], whitePhase[p]);
}

// ============================================================
// SHOW BANNER
// ============================================================

static char showBanner()
{
    console.clear();

    // Bendera Merah Putih
    drawFlag(1, 3, 0);

    // Tulisan blok JACK OS
    drawTitle(4, 25, CLR_RED, CLR_WHITE);

    // Developer JACK OS di bawah logo, diberi jarak satu baris kosong
    // agar tidak menempel pada bagian bawah tulisan JACK OS.
    console.writeAt(10, 25, "Developed By:", CLR_RED);

    console.writeAt(11, 25, "1. Endrawan Radhitya Ramadhani Saputra   |  ", CLR_WHITE);
    console.writeAt(11, 69, "11251024", CLR_RED);
    console.writeAt(12, 25, "2. Carenitha Khairunnisa Setyawati       |  ", CLR_WHITE);
    console.writeAt(12, 69, "11251046", CLR_RED);
    console.writeAt(13, 25, "3. Dzaky Icksan Kastara                  |  ", CLR_WHITE);
    console.writeAt(13, 69, "11251070", CLR_RED);
    console.writeAt(14, 25, "4. Huwaiza Ahmad Azfa                    |  ", CLR_WHITE);
    console.writeAt(14, 69, "11251094", CLR_RED);

    // Menu utama
    static const MenuItem items[] = {
        {"User Mode", '1', CLR_WHITE},
        {"Kernel Mode", '2', CLR_WHITE},
        {"Clear", '3', CLR_WHITE},
        {"Reboot", '0', CLR_WHITE}};

    const int itemCount = 4;
    int sel = 0;

    keyboard.clearArrows();

    for (int i = 0; i < itemCount; i++)
        drawMenuItem(16 + i, 28, items[i], i == sel);

    console.writeAt(
        21, 28,
        "Panah/roda mouse: pilih   Enter: OK",
        CLR_WHITE);

    // Animasi bendera dan denyut tulisan JACK OS berjalan sampai
    // Enter ditekan. Panah tetap diproses tanpa menghentikan animasi.
    int phase = 0;
    int logoPulse = 0;
    int frame = 0;

    while (true)
    {
        int delta = 0;
        int part = 0;

        // Roda mouse juga dapat memindahkan pilihan menu utama.
        if (ps2Mouse.takeScroll(&part))
            delta += part;

        if (keyboard.takeArrow(&part))
            delta += part;

        if (delta != 0)
        {
            int prev = sel;

            sel = (sel + delta) % itemCount;

            if (sel < 0)
                sel += itemCount;

            if (sel != prev)
            {
                drawMenuItem(16 + prev, 28, items[prev], false);
                drawMenuItem(16 + sel, 28, items[sel], true);
            }
        }

        char ch = 0;

        if (keyboard.tryGetChar(&ch) && ch == '\n')
            return items[sel].key;

        phase = (phase + 1) & 7;
        drawFlag(1, 3, phase);

        // Denyut logo berganti lebih lambat dari gelombang bendera.
        if ((frame & 1) == 0)
        {
            logoPulse = (logoPulse + 1) & 7;
            drawTitlePulse(4, 25, logoPulse);
        }

        frame++;
        flagWaveDelay();
    }
}

// ============================================================
// USER MODE MENU
// ============================================================

static void userModeMenu()
{
    static const MenuItem items[] = {
        {"Inventory Management", '1', CLR_WHITE},
        {"Back to Main Menu", '0', CLR_WHITE}};

    while (true)
    {
        console.clear();

        console.writeAt(
            3, 25,
            "========== USER MODE ==========",
            CLR_RED);

        console.writeAt(
            11, 4,
            "Panah atas/bawah: pilih   Enter: OK",
            CLR_WHITE);

        char choice = pilihMenu(7, 28, items, 2, nullptr);

        if (choice == '1')
        {
            showStokDashboard();

            thread_t *stokThread =
                create_thread("INVENTORY", taskStokApp);

            if (stokThread != nullptr)
            {
                // create_thread() sudah memasukkan thread
                // ke Ready Queue. Tidak perlu scheduler_add().
                scheduler_run();
            }
            else
            {
                console.print(
                    "Gagal membuat thread aplikasi stok.\n",
                    CLR_RED);
            }

            // Tampilkan petunjuk kembali di bawah pesan keluar aplikasi,
            // bukan menimpa header/daftar barang di panel kiri.
            console.setCursor(23, 2);
            console.print("Tekan tombol apa saja untuk kembali...", CLR_WHITE);
            keyboard.getChar();
        }
        else if (choice == '0')
        {
            return;
        }
        else
        {
            console.print("Pilihan tidak tersedia.\n", CLR_RED);
            keyboard.getChar();
        }
    }
}

// ============================================================
// PROCESS & THREAD MENU
// ============================================================

static void processThreadMenu()
{
    static const MenuItem items[] = {
        {"Thread Information", '1', CLR_WHITE},
        {"Thread Demo", '2', CLR_WHITE},
        {"Back to Kernel Mode", '0', CLR_WHITE}};

    while (true)
    {
        console.clear();

        console.writeAt(
            1, 4,
            "========== PROCESS & THREAD ==========",
            CLR_RED);

        console.writeAt(
            8, 4,
            "Panah atas/bawah: pilih   Enter: OK",
            CLR_WHITE);

        char choice = pilihMenu(3, 6, items, 3, nullptr);

        if (choice == '1')
        {
            console.clear();

            console.print(
                "========== THREAD INFORMATION ==========\n",
                CLR_RED);

            showThreads();

            console.print("\nTekan tombol apa saja untuk kembali...");
            keyboard.getChar();
        }
        else if (choice == '2')
        {
            console.clear();

            runDemo();

            console.print("\nTekan tombol apa saja untuk kembali...");
            keyboard.getChar();
        }
        else if (choice == '0')
        {
            return;
        }
        else
        {
            console.print("Pilihan tidak tersedia.\n", CLR_RED);
            keyboard.getChar();
        }
    }
}

// ============================================================
// DEADLOCK DEMO
// ============================================================

static void runDeadlockDemo()
{
    console.clear();

    console.print("========== DEADLOCK DEMO ==========\n", CLR_RED);

    console.print("\nSkenario: Transaksi dan Laporan\n", CLR_WHITE);

    console.print("\n[Thread A] Memulai proses transaksi data...\n", CLR_WHITE);
    console.print("[Thread B] Memulai proses pembuatan laporan...\n", CLR_WHITE);

    console.print("\n========== PROSES THREAD ==========\n", CLR_RED);

    console.print("\nThread A:\n", CLR_WHITE);
    console.print("- Mengakses Data Transaksi\n", CLR_WHITE);
    console.print("- Mengunci Resource 1\n", CLR_WHITE);
    console.print("- Membutuhkan Resource 2\n", CLR_RED);

    console.print("\nThread B:\n", CLR_WHITE);
    console.print("- Mengakses Data Laporan\n", CLR_WHITE);
    console.print("- Mengunci Resource 2\n", CLR_WHITE);
    console.print("- Membutuhkan Resource 1\n", CLR_RED);

    console.print("\n========== STATUS RESOURCE ==========\n", CLR_RED);
    console.print("Resource 1 : Locked oleh Thread A\n", CLR_WHITE);
    console.print("Resource 2 : Locked oleh Thread B\n", CLR_WHITE);

    console.print("\n========== STATUS THREAD ==========\n", CLR_RED);
    console.print("Thread A : WAITING - Menunggu Resource 2\n", CLR_WHITE);
    console.print("Thread B : WAITING - Menunggu Resource 1\n", CLR_WHITE);

    console.print("\n========== DEADLOCK ==========\n", CLR_RED);

    console.print(
        "Thread A tidak dapat melanjutkan transaksi.\n",
        CLR_WHITE);

    console.print(
        "Thread B tidak dapat melanjutkan laporan.\n",
        CLR_WHITE);

    console.print(
        "Keduanya saling menunggu resource.\n",
        CLR_WHITE);

    console.print(
        "Terjadi kondisi DEADLOCK!\n",
        CLR_RED);

    console.print("\n========== PENJELASAN ==========\n", CLR_RED);

    console.print(
        "Deadlock terjadi ketika thread saling menunggu\n",
        CLR_WHITE);

    console.print(
        "resource yang sedang dikuasai thread lainnya,\n",
        CLR_WHITE);

    console.print(
        "sehingga kedua proses tidak dapat dilanjutkan.\n",
        CLR_WHITE);

    console.print("\nDemo ini merupakan simulasi terkontrol.\n", CLR_WHITE);
}

static void izinTampilkanHeader()
{
    console.writeAt(
        1, 4,
        "========== SISTEM IZIN ==========",
        CLR_RED);

    console.writeAt(3, 4, "Mode eksekusi aplikasi : ", CLR_WHITE);
    console.writeAt(3, 29, modeName(g_mode), CLR_RED);

    console.writeAt(5, 4, "Izin mode USER:", CLR_WHITE);
}

// Menyusun label "Nama : ON/OFF" tanpa sprintf (freestanding).
static void izinBuatLabel(
    char *buf,
    int max,
    const char *nama,
    bool aktif)
{
    int i = 0;

    while (nama[i] != '\0' && i < max - 1)
    {
        buf[i] = nama[i];
        i++;
    }

    const char *status = aktif ? "ON" : "OFF";

    for (int j = 0; status[j] != '\0' && i < max - 1; j++)
        buf[i++] = status[j];

    buf[i] = '\0';
}

static void izinCetakHasil(const char *operasi, RdResult r)
{
    console.print(operasi, CLR_WHITE);

    if (r == RD_ACCESS_DENIED)
        console.print("  -> TIDAK DITERIMA\n", CLR_RED);
    else
        console.print("  -> DITERIMA\n", CLR_WHITE);
}

static void izinDiamHook(const char *op)
{
    (void)op;
}

static void izinUji()
{
    console.clear();

    console.print("========== UJI HAK AKSES ==========\n", CLR_RED);
    console.print("Akses lewat gerbang system call.\n\n", CLR_WHITE);

    sysDenyHook = izinDiamHook;

    console.print("Lewat gerbang system call:\n", CLR_WHITE);

    u32 id = 0;
    RdResult r = sys_add_item("Uji Izin", 1, &id);
    izinCetakHasil("   tambah barang", r);

    bool barangUjiAda = (r == RD_OK);

    if (!barangUjiAda)
    {
        CpuMode prev = kernel_enter();
        barangUjiAda = (ramdisk_add("Uji Izin", 1, &id) == RD_OK);
        kernel_leave(prev);
    }

    if (barangUjiAda)
    {
        r = sys_update_stock(id, 2);
        izinCetakHasil("   ubah stok    ", r);

        r = sys_delete_item(id);
        izinCetakHasil("   hapus barang ", r);

        if (r == RD_OK)
            barangUjiAda = false;
    }
    if (barangUjiAda)
    {
        CpuMode prev = kernel_enter();
        ramdisk_delete(id);
        kernel_leave(prev);
    }

    bool boleh = sysPermit(PERM_LIST, "barang");
    izinCetakHasil("   lihat barang ", boleh ? RD_OK : RD_ACCESS_DENIED);

    boleh = sysPermit(PERM_SAVE, "simpan");
    izinCetakHasil("   simpan data  ", boleh ? RD_OK : RD_ACCESS_DENIED);

    sysDenyHook = nullptr;

    console.print("\nMode setelah system call: ", CLR_WHITE);
    console.print(modeName(g_mode), CLR_RED);
    console.print("\nData barang asli tidak berubah oleh uji ini.\n", CLR_WHITE);
}

static void sistemIzinMenu()
{
    int selection = 0;

    while (true)
    {
        char label1[32];
        char label2[32];
        char label3[32];
        char label4[32];
        char label5[32];
        char label6[32];
        bool semuaAktif = (userPerms & PERM_ALL) == PERM_ALL;

        izinBuatLabel(label1, sizeof(label1), "Tambah barang : ",
                      (userPerms & PERM_ADD) != 0);
        izinBuatLabel(label2, sizeof(label2), "Lihat barang  : ",
                      (userPerms & PERM_LIST) != 0);
        izinBuatLabel(label3, sizeof(label3), "Ubah stok     : ",
                      (userPerms & PERM_UPDATE) != 0);
        izinBuatLabel(label4, sizeof(label4), "Hapus barang  : ",
                      (userPerms & PERM_DELETE) != 0);
        izinBuatLabel(label5, sizeof(label5), "Simpan data   : ",
                      (userPerms & PERM_SAVE) != 0);
        izinBuatLabel(label6, sizeof(label6), "Semua izin    : ",
                      semuaAktif);

        MenuItem items[8] = {
            {label1, '1', (u8)((userPerms & PERM_ADD) ? CLR_WHITE : CLR_RED)},
            {label2, '2', (u8)((userPerms & PERM_LIST) ? CLR_WHITE : CLR_RED)},
            {label3, '3', (u8)((userPerms & PERM_UPDATE) ? CLR_WHITE : CLR_RED)},
            {label4, '4', (u8)((userPerms & PERM_DELETE) ? CLR_WHITE : CLR_RED)},
            {label5, '5', (u8)((userPerms & PERM_SAVE) ? CLR_WHITE : CLR_RED)},
            {"Uji hak akses", '6', CLR_WHITE},
            {label6, '7', (u8)(semuaAktif ? CLR_WHITE : CLR_RED)},
            {"Kembali", '0', CLR_WHITE}};

        console.clear();
        izinTampilkanHeader();

        drawScrollHintRight("Panah/roda: pilih  Enter: OK");

        char choice = pilihMenu(6, 6, items, 8, &selection);

        if (choice == '1')
            userPerms ^= PERM_ADD;
        else if (choice == '2')
            userPerms ^= PERM_LIST;
        else if (choice == '3')
            userPerms ^= PERM_UPDATE;
        else if (choice == '4')
            userPerms ^= PERM_DELETE;
        else if (choice == '5')
            userPerms ^= PERM_SAVE;
        else if (choice == '6')
        {
            izinUji();

            console.print("\nTekan tombol apa saja untuk kembali...");
            waitScreenWithScroll();
        }
        else if (choice == '7')
            userPerms = semuaAktif ? 0 : PERM_ALL;
        else if (choice == '0')
            return;
    }
}

static void systemTestingMenu()
{
    static const MenuItem items[] = {
        {"Informasi Sistem", '1', CLR_WHITE},
        {"Memory Management", '2', CLR_WHITE},
        {"Synchronization Test", '3', CLR_WHITE},
        {"Hapus Storage", '4', CLR_WHITE},
        {"Deadlock Demo", '5', CLR_WHITE},
        {"Penjadwalan CPU Preemptive", '6', CLR_WHITE},
        {"Sistem Izin", '7', CLR_WHITE},
        {"Back to Kernel Mode", '0', CLR_WHITE}};

    while (true)
    {
        console.clear();

        console.writeAt(
            1, 4,
            "========== SYSTEM & TESTING ==========",
            CLR_RED);

        drawScrollHintRight("Panah/roda: pilih  Enter: OK");

        char choice = pilihMenu(3, 6, items, 8, nullptr);

        if (choice == '1')
        {
            console.clear();

            console.print(
                "========== SYSTEM INFORMATION ==========\n",
                CLR_RED);

            console.print("JACK OS v1.2\n", CLR_WHITE);
            console.print("Arsitektur : x86 32-bit\n", CLR_WHITE);
            console.print("Bahasa     : C++ freestanding + Assembly\n", CLR_WHITE);
            console.print("Fitur      : VGA, Keyboard, Thread, Scheduler\n", CLR_WHITE);

            console.print("\nTekan tombol apa saja untuk kembali...");
            waitScreenWithScroll();
        }
        else if (choice == '2')
        {
            console.clear();

            showMem();

            console.print("\nTekan tombol apa saja untuk kembali...");
            waitScreenWithScroll();
        }
        else if (choice == '3')
        {
            runSynchronizationTest();

            console.print("\nTekan tombol apa saja untuk kembali...");
            syncWaitWithScroll();
        }
        else if (choice == '4')
        {
            hapusStorage();

            console.print("\nTekan tombol apa saja untuk kembali...");
            waitScreenWithScroll();
        }
        else if (choice == '5')
        {
            runDeadlockDemo();

            console.print("\nTekan tombol apa saja untuk kembali...");
            waitScreenWithScroll();
        }
        else if (choice == '6')
        {
            console.clear();

            console.writeAt(
                0, 0,
                "========== PENJADWALAN CPU PREEMPTIVE ==========",
                CLR_RED);
            console.writeAt(
                1, 0,
                "Round Robin: PIT IRQ0 -> context switch -> iret",
                CLR_WHITE);
            console.setCursor(3, 0);

            console.print("Jumlah thread (2-3) [2]: ", CLR_WHITE);
            int threadCount = readDecimalInput(2, 3, 2);

            console.print("Kuantum tick (1-10) [5]: ", CLR_WHITE);
            int quantumTicks = readDecimalInput(1, 10, 5);

            console.clear();

            console.writeAt(
                0, 0,
                "========== PENJADWALAN CPU PREEMPTIVE ==========",
                CLR_RED);
            console.writeAt(
                1, 0,
                "Round Robin: PIT IRQ0 -> context switch -> iret",
                CLR_WHITE);
            console.setCursor(3, 0);

            preemptReportReset();

            // Uji utama: preemption aktif.
            preempt_test_run(
                printPreempt,
                (unsigned int)threadCount,
                (unsigned int)quantumTicks,
                0);

            // Uji kontrol: tick tetap berjalan, tetapi switch dimatikan.
            preempt_test_run(
                printPreempt,
                (unsigned int)threadCount,
                (unsigned int)quantumTicks,
                1);

            // Tampilkan hasil; panah kiri/kanan menggeser layar.
            preemptReportShow();
        }
        else if (choice == '7')
        {
            sistemIzinMenu();
        }
        else if (choice == '0')
        {
            return;
        }
        else
        {
            console.print("Pilihan tidak tersedia.\n", CLR_RED);
            keyboard.getChar();
        }
    }
}

// ============================================================
// KERNEL MODE MENU
// ============================================================

static void kernelModeMenu()
{
    static const MenuItem items[] = {
        {"Process & Thread", '1', CLR_WHITE},
        {"System & Testing", '2', CLR_WHITE},
        {"Back to Main Menu", '0', CLR_WHITE}};

    while (true)
    {
        console.clear();

        console.writeAt(
            3, 25,
            "========== KERNEL MODE ==========",
            CLR_RED);

        console.writeAt(
            11, 4,
            "Panah atas/bawah: pilih   Enter: OK",
            CLR_WHITE);

        char choice = pilihMenu(7, 28, items, 3, nullptr);

        if (choice == '1')
        {
            processThreadMenu();
        }
        else if (choice == '2')
        {
            systemTestingMenu();
        }
        else if (choice == '0')
        {
            return;
        }
        else
        {
            console.print("Pilihan tidak tersedia.\n", CLR_RED);
            keyboard.getChar();
        }
    }
}

// ============================================================
// MAIN MENU
// ============================================================

static void mainMenu()
{
    while (true)
    {
        char choice = showBanner();

        if (choice == '1')
        {
            userModeMenu();
        }
        else if (choice == '2')
        {
            if (kernelPassword())
            {
                kernelModeMenu();
            }
        }
        else if (choice == '3')
        {
            console.clear();
        }
        else if (choice == '0')
        {
            console.clear();

            console.print("Restarting JACK OS...\n", CLR_RED);

            outb(0x64, 0xFE);

            while (true)
            {
            }
        }
        else
        {
            console.print("Pilihan tidak tersedia.\n", CLR_RED);
            keyboard.getChar();
        }
    }
}

// ============================================================
// KERNEL ENTRY POINT
// ============================================================
static void testATA()
{
    console.print("\n=== ATA PIO TEST ===\n");

    ATAResult result = ata_init();

    if (result != ATA_OK)
    {
        console.print("[ATA] Gagal mendeteksi disk!\n");
        return;
    }

    console.print("[ATA] Disk berhasil terdeteksi!\n");

    console.print("[ATA] Jumlah sektor: ");
    ramdiskPrintNum(ata_get_sector_count(), 0);
    console.print("\n");

    static ata_u16 buffer[256];

    result = ata_read_sector(0, buffer);

    if (result != ATA_OK)
    {
        console.print("[ATA] Gagal membaca sektor 0!\n");
        return;
    }

    console.print("[ATA] Berhasil membaca sektor 0!\n");
}

extern "C" void kmain(void)
{
    vgaDisableBlink();

    console.setColor(CLR_WHITE);
    mem::init();
    ramdisk.init();
    scheduler_init();
    if (ps2Mouse.init())
    {
        if (ps2Mouse.wheelSupported())
            console.print("[PS2] Mouse scroll siap.\n", CLR_WHITE);
        else
            console.print("[PS2] Mouse terdeteksi, wheel tidak tersedia.\n", CLR_RED);
    }
    else
    {
        console.print("[PS2] Mouse gagal diinisialisasi.\n", CLR_RED);
    }
    mutex_set_logger(logMutexEvent);
    testATA();
    StorageResult initResult = storage_init();

    if (initResult == STORAGE_OK)
    {
        console.print("\n[STORAGE] Memeriksa data disk...\n", CLR_WHITE);
        StorageResult loadResult = storage_load();

        if (loadResult == STORAGE_OK)
        {
            console.print("Data berhasil dimuat!\n", CLR_WHITE);
        }
    }
    else
    {
        console.print("Disk tidak tersedia!\n", CLR_RED);
    }
    console.print(
        "\nTekan tombol apa saja untuk masuk ke Main Menu...",
        CLR_WHITE);

    keyboard.getChar();

    mainMenu();
}