#pragma once
static bool stokAppAktif = false;
static int stokRow = 2;
static int stokCol = 2;

// ================= OUTPUT PANEL KIRI =================

static void stokPrint(const char *str, u8 clr = CLR_WHITE)
{
    if (str == nullptr)
        return;

    for (int i = 0; str[i] != '\0'; i++)
    {
        if (str[i] == '\n')
        {
            stokRow++;
            stokCol = 2;
            continue;
        }

        if (stokCol >= 39)
        {
            stokRow++;
            stokCol = 2;
        }

        if (stokRow >= 25)
            return;

        char temp[2] = {str[i], '\0'};
        sys_write_at(stokRow, stokCol, temp, clr);
        stokCol++;
    }
}

static void stokPrintNumber(u32 number, u8 clr)
{
    char digits[12];
    int count = 0;

    if (number == 0)
    {
        stokPrint("0", clr);
        return;
    }

    while (number > 0 && count < 12)
    {
        digits[count++] = '0' + (number % 10);
        number /= 10;
    }

    while (count > 0)
    {
        char temp[2] = {digits[--count], '\0'};
        stokPrint(temp, clr);
    }
}
static void stokPrintId(u32 id)
{
    if (id < 10)
        stokPrint("000", CLR_WHITE);
    else if (id < 100)
        stokPrint("00", CLR_WHITE);
    else if (id < 1000)
        stokPrint("0", CLR_WHITE);

    stokPrintNumber(id, CLR_WHITE);
}

// ================= INPUT KEYBOARD =================

static void stokAsk(const char *label, char *buf, int maxLen)
{
    stokPrint(label, CLR_WHITE);

    if (buf == nullptr || maxLen <= 0)
        return;

    int len = 0;
    buf[0] = '\0';

    // Shell menunggu input pengguna.
    shellMonitorSetState(SHELL_MONITOR_WAITING);

    while (true)
    {
        char ch;

        if (!sys_try_getchar(&ch))
        {
            yield();
            continue;
        }

        if (ch == '\n')
        {
            buf[len] = '\0';
            stokPrint("\n", CLR_WHITE);

            // Input sudah diterima.
            shellMonitorSetState(SHELL_MONITOR_READY);

            // Shell siap memproses input.
            shellMonitorSetState(SHELL_MONITOR_RUNNING);

            return;
        }

        if (ch == '\b')
        {
            if (len > 0)
            {
                len--;
                buf[len] = '\0';

                if (stokCol > 2)
                    stokCol--;
                else if (stokRow > 2)
                {
                    stokRow--;
                    stokCol = 38;
                }

                sys_write_at(stokRow, stokCol, " ", CLR_WHITE);
            }

            continue;
        }

        if (ch >= 32 && ch < 127 && len < maxLen - 1)
        {
            buf[len++] = ch;
            buf[len] = '\0';

            char temp[2] = {ch, '\0'};
            stokPrint(temp, CLR_WHITE);
        }
    }
}

// ================= PESAN IZIN DITOLAK =================
// Pesan ditampung dulu lalu digambar di baris 14 panel kiri,
// supaya tidak menimpa judul dan tidak ikut terhapus saat menu digambar ulang.

static char stokPesanTolak[40];
static bool stokAdaPesanTolak = false;

static void stokDenyHook(const char *op)
{
    // Nama operasi (sesuai menu) untuk tiap izin.
    const char *nama = "operasi ini";

    if (strEqual(op, "tambah"))
        nama = "Tambah barang";
    else if (strEqual(op, "barang"))
        nama = "Lihat barang";
    else if (strEqual(op, "ubah"))
        nama = "Ubah stok";
    else if (strEqual(op, "hapus"))
        nama = "Hapus barang";
    else if (strEqual(op, "simpan"))
        nama = "Simpan data";

    const char *awal = "Akses ";
    const char *akhir = " ditolak";
    int n = 0;

    for (int k = 0; awal[k] != '\0'; k++)
        stokPesanTolak[n++] = awal[k];

    for (int k = 0; nama[k] != '\0'; k++)
        stokPesanTolak[n++] = nama[k];

    for (int k = 0; akhir[k] != '\0'; k++)
        stokPesanTolak[n++] = akhir[k];

    stokPesanTolak[n] = '\0';
    stokAdaPesanTolak = true;
}

// ================= PESAN ERROR =================

static void stokShowError(RdResult r)
{
    if (r == RD_ACCESS_DENIED)
        return;

    stokPrint(rdMessage(r), CLR_RED);
    stokPrint("\n", CLR_RED);
}

// ================= RAM MONITOR =================
// Menampilkan barang yang BARU ditambahkan dan BELUM disimpan ke storage.
// Setelah "5. Simpan data" berhasil, daftar ini dikosongkan.

#define RAMMON_TOP 8   // baris judul panel kanan
#define RAMMON_ROWS 14 // jumlah baris daftar (baris 10..23)
#define RAMMON_NAME_LEN 24

struct RamMonEntry
{
    char name[RAMMON_NAME_LEN];
    long stock;
};

static RamMonEntry ramMonList[RAMMON_ROWS];
static int ramMonCount = 0; // jumlah barang di daftar (maks RAMMON_ROWS)
static int ramMonTotal = 0; // total barang baru sejak penyimpanan terakhir

static void ramMonClear()
{
    ramMonCount = 0;
    ramMonTotal = 0;
}

static void ramMonAdd(const char *name, long stock)
{
    // Daftar penuh: buang yang paling lama, simpan yang terbaru.
    if (ramMonCount == RAMMON_ROWS)
    {
        for (int i = 1; i < RAMMON_ROWS; i++)
            ramMonList[i - 1] = ramMonList[i];

        ramMonCount--;
    }

    RamMonEntry &e = ramMonList[ramMonCount++];

    int i = 0;
    // Lewati spasi di awal nama (sama seperti yang disimpan RAMDisk).
    while (name != nullptr && *name == ' ')
        name++;

    while (name != nullptr && name[i] != '\0' && i < RAMMON_NAME_LEN - 1)
    {
        e.name[i] = name[i];
        i++;
    }

    e.name[i] = '\0';
    e.stock = stock;
    ramMonTotal++;
}

static int ramMonWriteNumber(int row, int col, long value, u8 clr)
{
    char digits[14];
    int count = 0;

    if (value < 0)
        value = 0;

    if (value == 0)
        digits[count++] = '0';

    while (value > 0 && count < 13)
    {
        digits[count++] = (char)('0' + (value % 10));
        value /= 10;
    }

    int c = col;

    while (count > 0)
        console.putCell(row, c++, (u8)digits[--count], clr);

    return c;
}

static void ramMonDraw()
{
    // Bersihkan seluruh panel RAM monitor.
    for (int r = RAMMON_TOP; r < 25; r++)
        for (int c = 41; c < 80; c++)
            console.putCell(r, c, ' ', CLR_WHITE);

    console.writeAt(RAMMON_TOP, 42, "RAM MONITOR", CLR_RED);

    if (ramMonTotal == 0)
    {
        console.writeAt(RAMMON_TOP + 1, 42, "Belum ada barang baru.", CLR_WHITE);
        console.writeAt(RAMMON_TOP + 2, 42, "(semua data sudah tersimpan)", CLR_POLE);
        return;
    }

    // Jumlah barang yang belum disimpan, di sebelah judul.
    int c = ramMonWriteNumber(RAMMON_TOP, 55, ramMonTotal, CLR_WHITE);
    console.writeAt(RAMMON_TOP, c + 1, "belum disimpan", CLR_WHITE);

    console.writeAt(RAMMON_TOP + 1, 42, "NAMA BARANG", CLR_WHITE);
    console.writeAt(RAMMON_TOP + 1, 68, "STOK", CLR_WHITE);

    for (int i = 0; i < ramMonCount; i++)
    {
        int row = RAMMON_TOP + 2 + i;

        console.writeAt(row, 42, ramMonList[i].name, CLR_WHITE);
        ramMonWriteNumber(row, 68, ramMonList[i].stock, CLR_WHITE);
    }
}

// ================= INDIKATOR SCROLL PANEL KIRI =================
// Karena layar terbagi dua, indikator diletakkan di kanan bawah panel kiri
// (baris 24, kolom 2..38) agar tidak menimpa THREAD/RAM MONITOR.

#define STOK_LEFT_LAST_COL 38

static int stokHintNum(char *buf, int pos, int value)
{
    char digits[12];
    int n = 0;

    if (value == 0)
        digits[n++] = '0';
    else
    {
        while (value > 0)
        {
            digits[n++] = (char)('0' + (value % 10));
            value /= 10;
        }
    }

    while (n > 0)
        buf[pos++] = digits[--n];

    return pos;
}

static void stokListHint(int offset, int total)
{
    char text[48];
    int pos = 0;

    if (total > 9)
    {
        const char *awal = "BARIS ";
        const char *akhir = "  [roda/panah]";

        for (int i = 0; awal[i] != '\0'; i++)
            text[pos++] = awal[i];

        pos = stokHintNum(text, pos, offset + 1);
        text[pos++] = '-';
        pos = stokHintNum(text, pos, offset + 9);
        text[pos++] = '/';
        pos = stokHintNum(text, pos, total);

        for (int i = 0; akhir[i] != '\0'; i++)
            text[pos++] = akhir[i];
    }
    else
    {
        const char *akhir = "ESC: kembali";

        for (int i = 0; akhir[i] != '\0'; i++)
            text[pos++] = akhir[i];
    }

    text[pos] = '\0';

    int start = STOK_LEFT_LAST_COL + 1 - pos;

    if (start < 2)
        start = 2;

    char blank[40];

    for (int i = 0; i < 39; i++)
        blank[i] = ' ';

    blank[39] = '\0';

    sys_write_at(24, 0, blank, CLR_WHITE);
    sys_write_at(24, start, text, CLR_RED);
}

// ================= CRUD =================

static void stokMenuLihat()
{
    int offset = 0;
    int totalItems = 0;

    // Tampilkan daftar pertama.
    RdResult result = sys_list_items_panel(offset, &totalItems);

    if (result != RD_OK)
        return;

    shellMonitorSetState(SHELL_MONITOR_WAITING);
    stokListHint(offset, totalItems);

    while (true)
    {
        char key = 0;
        bool keyAvailable = sys_try_getchar(&key);

        int delta = 0;
        bool scrollAvailable = sys_mouse_take_scroll(&delta);

        int arrowDelta = 0;
        bool arrowAvailable = sys_keyboard_take_arrow(&arrowDelta);

        int change = 0;

        // Arah roda mouse dibuat sama dengan halaman kernel (invers).
        if (scrollAvailable)
            change += delta;

        if (arrowAvailable)
            change += arrowDelta;

        if (keyAvailable)
        {
            if (key == 27)
                break;

            if (key == 'w' || key == 'W')
                change -= 1;
            else if (key == 's' || key == 'S')
                change += 1;
        }

        int maxOffset = (totalItems > 9) ? totalItems - 9 : 0;
        int newOffset = offset + change;

        if (newOffset < 0)
            newOffset = 0;

        if (newOffset > maxOffset)
            newOffset = maxOffset;

        if (newOffset != offset)
        {
            offset = newOffset;

            sys_list_items_panel(offset, &totalItems);
            stokListHint(offset, totalItems);
        }

        if (!keyAvailable && !scrollAvailable && !arrowAvailable)
            yield();
    }

    shellMonitorSetState(SHELL_MONITOR_RUNNING);

    // Bersihkan indikator scroll di panel kiri.
    char blank[40];

    for (int i = 0; i < 39; i++)
        blank[i] = ' ';

    blank[39] = '\0';

    sys_write_at(24, 0, blank, CLR_WHITE);
}

static void stokMenuTambah()
{
    char nama[40], stokTxt[24];

    stokAsk("Nama barang : ", nama, sizeof(nama));
    stokAsk("Jumlah stok : ", stokTxt, sizeof(stokTxt));

    long stok;

    if (!rdParseLong(stokTxt, stok))
    {
        stokPrint("Stok harus berupa angka.\n", CLR_RED);
        return;
    }

    u32 id = 0;
    RdResult r = sys_add_item(nama, stok, &id);

    if (r != RD_OK)
    {
        stokShowError(r);
        return;
    }

    stokPrint("Barang ditambahkan: ID ", CLR_WHITE);
    stokPrintId(id);
    stokPrint(".\n", CLR_WHITE);

    // Catat di RAM monitor (belum disimpan ke storage).
    ramMonAdd(nama, stok);
    ramMonDraw();
}

static void stokMenuUbah()
{
    char idTxt[24], stokTxt[24];

    sys_list_items_panel();

    stokAsk("ID barang        : ", idTxt, sizeof(idTxt));
    stokAsk("Jumlah stok baru : ", stokTxt, sizeof(stokTxt));

    long id, stok;

    if (!rdParseLong(idTxt, id) || id <= 0 ||
        !rdParseLong(stokTxt, stok))
    {
        stokPrint("ID dan stok harus berupa angka.\n", CLR_RED);
        return;
    }

    RdResult r = sys_update_stock((u32)id, stok);

    if (r != RD_OK)
    {
        stokShowError(r);
        return;
    }

    stokPrint("Stok barang ID ", CLR_WHITE);
    stokPrintId((u32)id);
    stokPrint(" diubah menjadi ", CLR_WHITE);
    stokPrintNumber((u32)stok, CLR_WHITE);
    stokPrint(".\n", CLR_WHITE);
}

static void stokMenuHapus()
{
    char idTxt[24], yakin[8];

    sys_list_items_panel();

    stokAsk("ID barang        : ", idTxt, sizeof(idTxt));

    long id;

    if (!rdParseLong(idTxt, id) || id <= 0)
    {
        stokPrint("ID harus berupa angka.\n", CLR_RED);
        return;
    }

    stokAsk("Yakin hapus? (Y/n) : ", yakin, sizeof(yakin));

    if (!(yakin[0] == 'Y' && yakin[1] == '\0'))
    {
        stokPrint("Dibatalkan.\n", CLR_WHITE);
        return;
    }

    RdResult r = sys_delete_item((u32)id);

    if (r != RD_OK)
    {
        stokShowError(r);
        return;
    }

    stokPrint("Barang ID ", CLR_WHITE);
    stokPrintId((u32)id);
    stokPrint(" dihapus.\n", CLR_WHITE);
}

// ================= MENU NAVIGASI PANAH =================

static void stokMenuBersihkanBaris(int row)
{
    char kosong[40];

    for (int i = 0; i < 39; i++)
        kosong[i] = ' ';

    kosong[39] = '\0';

    sys_write_at(row, 0, kosong, CLR_WHITE);
}

static void stokMenuGambarItem(int row, const char *label, bool selected)
{
    stokMenuBersihkanBaris(row);

    if (selected)
        sys_write_at(row, 0, ">", CLR_RED);

    sys_write_at(
        row, 2,
        label,
        selected ? CLR_MENU_SELECTED : CLR_WHITE);
}

// Menu aplikasi stok: panah atas/bawah untuk memilih, Enter untuk OK.
// Angka tidak lagi dipakai sebagai input pilihan.
static char stokPilihMenu()
{
    static const char *labels[] = {
        "Lihat daftar barang",
        "Tambah barang",
        "Ubah jumlah stok",
        "Hapus barang",
        "Simpan data",
        "Keluar"};

    static const char keys[] = {'1', '2', '3', '4', '5', '0'};

    const int jumlah = 6;
    int sel = 0;

    sys_keyboard_clear_arrows();

    for (int i = 0; i < jumlah; i++)
        stokMenuGambarItem(15 + i, labels[i], i == sel);

    // Shell sedang menunggu pilihan pengguna.
    shellMonitorSetState(SHELL_MONITOR_WAITING);

    while (true)
    {
        int delta = 0;
        int part = 0;

        // Roda mouse juga dapat memindahkan pilihan menu.
        if (sys_mouse_take_scroll(&part))
            delta += part;

        if (sys_keyboard_take_arrow(&part))
            delta += part;

        if (delta != 0)
        {
            int prev = sel;

            sel = (sel + delta) % jumlah;

            if (sel < 0)
                sel += jumlah;

            if (sel != prev)
            {
                stokMenuGambarItem(15 + prev, labels[prev], false);
                stokMenuGambarItem(15 + sel, labels[sel], true);
            }
        }

        char ch = 0;

        if (sys_try_getchar(&ch) && ch == '\n')
        {
            // Output aksi berikutnya mulai di bawah menu.
            stokRow = 22;
            stokCol = 2;

            shellMonitorSetState(SHELL_MONITOR_READY);
            shellMonitorSetState(SHELL_MONITOR_RUNNING);

            return keys[sel];
        }

        yield();
    }
}

// ================= MENU APLIKASI =================
static void runStokApp()
{
    stokRow = 2;
    stokCol = 2;

    // Pesan penolakan izin tampil di panel aplikasi, bukan di posisi kursor.
    sysDenyHook = stokDenyHook;
    stokAdaPesanTolak = false;

    stokPrint("=== APLIKASI STOK BARANG ===\n", CLR_RED);

    // Pesan penyimpanan sementara.
    const char *pesanSimpan = nullptr;
    u8 warnaPesanSimpan = CLR_WHITE;

    while (true)
    {
        // Bersihkan area menu dan input.
        char kosong[40];

        for (int i = 0; i < 39; i++)
            kosong[i] = ' ';

        kosong[39] = '\0';

        for (int r = 14; r < 25; r++)
            sys_write_at(r, 0, kosong, CLR_WHITE);

        // Tampilkan pesan simpan di bawah petunjuk scroll.
        if (pesanSimpan != nullptr)
        {
            sys_write_at(
                14, 2,
                pesanSimpan,
                warnaPesanSimpan);
        }

        // Pesan izin ditolak (merah), tampil satu kali di baris 14.
        if (stokAdaPesanTolak)
        {
            sys_write_at(14, 2, stokPesanTolak, CLR_RED);
            stokAdaPesanTolak = false;
        }

        // Menu dimulai dari baris 15 dan dipilih dengan panah + Enter.
        char pilih = stokPilihMenu();

        // Pesan simpan dihapus ketika pengguna memilih
        // operasi selain simpan.
        if (pilih != '5')
        {
            pesanSimpan = nullptr;

            sys_write_at(
                14, 2,
                "                                     ",
                CLR_WHITE);
        }

        switch (pilih)
        {
        case '1':
            stokMenuLihat();
            break;

        case '2':
            stokMenuTambah();
            break;

        case '3':
            stokMenuUbah();
            break;

        case '4':
            stokMenuHapus();
            break;

        case '5':
        {
            RdResult result = sys_save_storage();

            if (result == RD_OK)
            {
                pesanSimpan = "Data berhasil disimpan!";
                warnaPesanSimpan = CLR_WHITE;

                // Semua perubahan sudah tersimpan: RAM monitor kosong lagi.
                ramMonClear();
                ramMonDraw();
            }
            else
            {
                pesanSimpan = "Gagal menyimpan data!";
                warnaPesanSimpan = CLR_RED;
            }

            break;
        }

        case '0':
            stokPrint("Keluar dari aplikasi stok.\n", CLR_RED);
            sysDenyHook = nullptr;
            return;

        default:
            stokPrint("Pilihan tidak dikenal.\n", CLR_RED);
            break;
        }
    }
}

// ================= THREAD APLIKASI =================
static void taskStokApp()
{
    // Inventory mulai aktif.
    stokAppAktif = true;
    storageMonitorState = STORAGE_MONITOR_READY;

    // Shell baru dibuat.
    shellMonitorSetState(SHELL_MONITOR_NEW);

    // Shell siap digunakan.
    shellMonitorSetState(SHELL_MONITOR_READY);

    // Jalankan Inventory Shell.
    runStokApp();

    // Inventory selesai.
    stokAppAktif = false;

    // Shell dihentikan.
    shellMonitorSetState(SHELL_MONITOR_TERMINATED);
}