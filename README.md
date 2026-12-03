# JackOS

```text
█████  ███   ████ █   █        ███   ████
   █  █   █ █     █  █        █   █ █
   █  █████ █     ███         █   █  ███
█  █  █   █ █     █  █        █   █     █
 ██   █   █  ████ █   █        ███  ████
```

**JackOS** adalah sistem operasi edukasi berbasis kernel **x86 32-bit bare-metal** yang dibangun dari nol menggunakan **C++ freestanding**, **C**, dan **Assembly**. Kernel di-boot melalui standar **Multiboot** dan dijalankan langsung di emulator **QEMU** tanpa bergantung pada sistem operasi host.

Proyek ini dikembangkan sebagai tugas besar mata kuliah **Sistem Operasi** untuk mempelajari implementasi subsistem kernel modern secara nyata: manajemen thread dan penjadwalan, preemptive scheduling melalui interrupt timer, sinkronisasi, alokasi memori heap, penyimpanan persisten, proteksi mode USER/KERNEL, serta antarmuka pengguna berbasis teks.

---

## Fitur Utama

JackOS mengimplementasikan komponen-komponen berikut:

1. **Boot Multiboot & Kernel Bare-Metal**
   - Entry point Assembly `loader.s` dengan header Multiboot.
   - Stack kernel 2 MB dan linker script yang memuat kernel pada alamat fisik **1 MB**.
   - Dijalankan langsung melalui `qemu-system-i386 -kernel kernel.bin`.

2. **Antarmuka VGA Text Mode 80x25**
   - Banner animasi bendera dan logo **JACK OS**.
   - Menu interaktif dengan navigasi **panah atas/bawah** dan konfirmasi **Enter**.
   - Item menu terpilih ditandai panah merah dan latar merah terang dengan teks hitam.
   - Scrollback layar menggunakan **roda mouse**, **panah atas/bawah**, atau tombol **W/S**.
   - Panel log dan hasil pengujian yang dapat di-scroll.

3. **Driver Keyboard & Mouse PS/2**
   - Keyboard scan code set 1 ke ASCII, mendukung Shift, Caps Lock, Backspace, Enter, dan tombol panah.
   - Mouse PS/2 dengan dukungan **scroll wheel**.
   - Pembacaan input non-blocking untuk kebutuhan thread dan menu aplikasi.

4. **Manajemen Thread & Scheduler Kooperatif**
   - Thread Control Block (TCB) dengan stack mandiri 8 KB per thread.
   - Maksimal **10 thread** aktif.
   - Siklus hidup lengkap: `NEW` → `READY` → `RUNNING` → `WAITING` → `TERMINATED`.
   - Ready queue FIFO dan context switch melalui assembly `context_switch`.
   - Dukungan `yield()` dan `thread_sleep()` berbasis tick.

5. **Preemptive CPU Scheduling (Round Robin)**
   - Timer **PIT 100 Hz** yang terhubung ke **IRQ0**.
   - Context switch preemptive melalui `IRET` tanpa thread memanggil `yield()`.
   - Pengujian dengan 2–3 thread dan kuantum 1–10 tick.
   - Live trace real-time pada layar (baris IRQ0, THREAD, dan progres TICK), lengkap dengan pengujian kontrol tanpa preemption.
   - Rincian proses eksekusi per tick ditampilkan pada laporan hasil.
   - Laporan hasil dapat digeser **vertikal** (panah atas/bawah) dan **horizontal** (panah kiri/kanan).

6. **Sinkronisasi & Mutex**
   - Mutex dengan operasi `lock`, `unlock`, dan antrean tunggu sederhana.
   - Logger event mutex (`WAIT`, `LOCK`, `UNLOCK`) untuk ditampilkan pada panel monitor.
   - Simulasi inventory (penjualan dan restock) untuk menunjukkan pentingnya mutual exclusion.
   - Demo deadlock terkontrol beserta penjelasannya.

7. **Alokator Memori Heap**
   - Heap statis **512 KB** dengan strategi **first-fit**.
   - Alokasi selaras **16 byte**.
   - Perlindungan **double-free**, validasi pointer di luar heap, dan **coalescing** blok bebas bersebelahan.
   - Aman menghadapi kondisi kehabisan memori (mengembalikan `nullptr`, bukan crash).

8. **RAMDisk & Manajemen Stok Barang**
   - Tabel barang di memori dengan maksimal **64 item**.
   - Nama barang maksimal 19 karakter, stok 0–1.000.000.
   - Operasi CRUD lengkap: tambah, lihat, ubah stok, dan hapus.
   - Setiap item dialokasikan dinamis dari heap (`sizeof(RdItem) == 32` byte).

9. **Penyimpanan Persisten ATA PIO**
   - Driver ATA PIO untuk **Primary IDE Master**, mode 28-bit LBA, sektor 512 byte.
   - Sistem snapshot **A/B** pada sektor 1–64 (slot A) dan 65–128 (slot B).
   - Header snapshot berisi magic, versi, generation, checksum, dan commit marker.
   - Saat boot, sistem memuat snapshot dengan **generation terbaru** yang valid.
   - Data disimpan ke `disk.img` melalui menu **Simpan data** pada aplikasi stok.

10. **Proteksi USER/KERNEL & Hak Akses**
    - Pemisahan mode eksekusi `MODE_USER` dan `MODE_KERNEL`.
    - Fungsi driver dan operasi RAMDisk internal hanya dapat dipanggil dari mode kernel.
    - Aplikasi user mengakses layar, keyboard, dan penyimpanan melalui gerbang **system call** (`sys_*`).
    - Izin per operasi: `tambah`, `barang`, `ubah`, `hapus`, dan `simpan`.
    - Tombol **Semua izin** untuk mengaktifkan/mematikan seluruh izin sekaligus.
    - Pesan penolakan akses ditampilkan langsung di panel aplikasi.

11. **Aplikasi Inventory Interaktif**
    - Dashboard stok dengan panel daftar barang, thread monitor, dan RAM monitor.
    - Menu: Lihat daftar barang, Tambah barang, Ubah jumlah stok, Hapus barang, Simpan data, dan Keluar.
    - Daftar barang dapat di-scroll dengan panah atau roda mouse.
    - Status komponen (`KERNEL`, `INVENTORY`, `STORAGE`, `SHELL`) ditampilkan secara real-time.

---

## Struktur Proyek

```text
JackOS/
├── kernel/
│   ├── kernel.cpp                  # Kernel utama: VGA, keyboard, mouse, menu, shell, pengujian
│   ├── aplikasi/
│   │   └── stok_app.h              # Aplikasi inventory dan menu interaktifnya
│   ├── driver/
│   │   ├── ata.h                   # Driver ATA PIO (baca/tulis sektor disk)
│   │   ├── driver.h                # Driver layar & keyboard level kernel
│   │   └── sys_io.h                # Gerbang system call untuk aplikasi USER
│   ├── memori_menejeman/
│   │   ├── kmalloc.cpp             # Heap allocator first-fit + coalescing
│   │   ├── kmalloc.hpp             # Antarmuka alokator memori
│   │   └── memory.cpp              # Inisialisasi memori
│   ├── process/
│   │   ├── process.h               # TCB, status thread, API scheduler
│   │   ├── thread.c                # Pembuatan dan pengelolaan thread
│   │   ├── scheduler.c             # Ready queue, context switch, yield, sleep
│   │   ├── mutex.c                 # Implementasi mutex
│   │   ├── mutex.h                 # Antarmuka mutex dan logger
│   │   ├── preempt.c               # PIT/IRQ0, round robin preemptive, live trace
│   │   └── preempt.h               # Antarmuka pengujian preemptive
│   ├── Protection/
│   │   ├── protection.h            # Mode USER/KERNEL
│   │   ├── protection_cmd.h        # Perintah/demo proteksi
│   │   └── syscall.h               # System call dan pengecekan izin
│   └── ramdisk/
│       ├── ramdisk.h               # Struktur RAMDisk dan operasi CRUD
│       ├── ramdisk_cmd.h           # Perintah RAMDisk
│       └── storage.h               # Snapshot A/B, checksum, load/save
├── loader/
│   └── loader.s                    # Entry point Multiboot dan stack kernel
├── linker/
│   └── linker.ld                   # Linker script (kernel di 1 MB)
├── run                             # Skrip build dan eksekusi QEMU
├── disk.img                        # Disk image IDE (dibuat otomatis jika belum ada)
└── README.md
```

> File `kernel.bin`, `*.o`, dan `disk.img` adalah hasil build/runtime dan dapat dibuat ulang.

---

## Prasyarat

| Perangkat Lunak | Kegunaan |
|-----------------|----------|
| `clang` / `clang++` | Kompilator C/C++ freestanding untuk target `i686-elf` |
| `ld.lld` (LLVM) | Linker kernel 32-bit |
| `qemu-system-i386` | Emulator untuk menjalankan kernel |
| `qemu-img` | Pembuatan disk image `disk.img` |
| `bash` | Menjalankan skrip `./run` |

Proyek **tidak memakai Makefile**. Seluruh proses kompilasi, linking, pembuatan disk, dan eksekusi QEMU dijalankan oleh skrip `run`.

### Linux (Ubuntu/Debian)

```bash
sudo apt update
sudo apt install -y clang lld qemu-system-x86 qemu-utils
```

### Windows

Gunakan **Git Bash** atau **WSL**, lalu pastikan `clang++`, `ld.lld`, `qemu-system-i386`, dan `qemu-img` tersedia di `PATH`.

---

## Build & Menjalankan

Dari direktori utama proyek:

```bash
./run JACK_OS
```

Skrip akan:

1. Mengompilasi `kernel/kernel.cpp` dengan target `i686-elf`.
2. Mengompilasi modul `kmalloc`, `memory`, `thread`, `scheduler`, `mutex`, dan `preempt`.
3. Mengompilasi `loader/loader.s`.
4. Melakukan linking menjadi `kernel.bin`.
5. Membuat `disk.img` berukuran 64 MB jika belum ada.
6. Menjalankan kernel di QEMU dengan disk IDE terpasang.

Jika ingin membuat ulang disk dari nol, hapus `disk.img` lalu jalankan ulang skrip.

---

## Panduan Menu

### Main Menu

| Menu | Fungsi |
|------|--------|
| User Mode | Masuk ke aplikasi inventory |
| Kernel Mode | Masuk ke menu kernel (memerlukan password) |
| Clear | Membersihkan layar |
| Reboot | Restart sistem melalui controller keyboard |

Kata sandi bawaan untuk **Kernel Mode** adalah `jack123`. Menu utama dapat dipilih dengan panah atas/bawah atau roda mouse.

### User Mode → Inventory Management

Aplikasi inventory memakai layar terbagi dua. Indikator scroll daftar barang diletakkan di **kanan bawah panel kiri** agar tidak menimpa panel `THREAD MONITOR` dan `RAM MONITOR`.

| Menu | Fungsi |
|------|--------|
| Lihat daftar barang | Menampilkan daftar barang; scroll dengan panah, W/S, atau roda mouse; indikator `BARIS x-y/n` tampil di kanan bawah panel kiri; `ESC` kembali |
| Tambah barang | Menambahkan barang baru (nama dan stok) |
| Ubah jumlah stok | Mengubah stok berdasarkan ID barang |
| Hapus barang | Menghapus barang berdasarkan ID |
| Simpan data | Menyimpan snapshot ke `disk.img` |
| Keluar | Kembali ke Main Menu |

### Kernel Mode → Process & Thread

| Menu | Fungsi |
|------|--------|
| Thread Information | Menampilkan daftar thread dan statusnya |
| Thread Demo | Menjalankan demo dua thread dan perubahan status |
| Back to Kernel Mode | Kembali |

### Kernel Mode → System & Testing

| Menu | Fungsi |
|------|--------|
| Informasi Sistem | Menampilkan versi, arsitektur, dan fitur |
| Memory Management | Menampilkan statistik heap dan uji alokasi |
| Synchronization Test | Uji race condition dan penggunaan mutex |
| Hapus Storage | Menghapus seluruh data RAMDisk dan snapshot disk |
| Deadlock Demo | Simulasi kondisi deadlock |
| Penjadwalan CPU Preemptive | Uji Round Robin dengan PIT/IRQ0 |
| Sistem Izin | Mengatur izin operasi mode USER |
| Back to Kernel Mode | Kembali |

### Sistem Izin

| Menu | Fungsi |
|------|--------|
| Tambah barang | ON/OFF izin menambah barang |
| Lihat barang | ON/OFF izin melihat daftar barang |
| Ubah stok | ON/OFF izin mengubah stok |
| Hapus barang | ON/OFF izin menghapus barang |
| Simpan data | ON/OFF izin menyimpan ke disk |
| Uji hak akses | Menguji penolakan/izin melalui system call |
| Semua izin | Mengaktifkan atau mematikan seluruh izin sekaligus |
| Kembali | Kembali ke System & Testing |

---

## Pengujian Preemptive Scheduling

Menu **System & Testing → Penjadwalan CPU Preemptive** menjalankan dua pengujian:

1. **Uji utama**: preemption aktif.
   - PIT menghasilkan tick 100 Hz.
   - IRQ0 memicu `preempt_dispatch()`.
   - Thread dipilih bergiliran sesuai kuantum.
   - Context switch dilakukan melalui frame interrupt dan `IRET`.
2. **Uji kontrol**: tick tetap berjalan, tetapi switch otomatis dimatikan.
   - Membuktikan bahwa pergantian pada uji utama benar-benar berasal dari preemption.

Saat pengujian berjalan, layar menampilkan proses eksekusi secara **real-time** pada tiga baris status:

```text
IRQ0   : AAAAA|BBBBB|AAAAA|BBBBB|AAAAA|BBBBB|AAAAA|BBBBB
THREAD : AAAAABBBBBAAAAABBBBBAAAAABBBBBAAAAABBBBB
TICK:     40  KUANTUM:  5 tick  THREAD:  2  MODE: PREEMPTIVE
```

- Baris `IRQ0` mencatat thread yang mengeksekusi setiap tick; tanda `|` adalah momen context switch.
- Baris `THREAD` dicatat oleh thread itu sendiri, membuktikan thread benar-benar berjalan.
- Baris `TICK` menunjukkan progres tick, kuantum, jumlah thread, dan mode pengujian secara langsung.

Setelah selesai, hasil menampilkan jejak giliran, **rincian proses eksekusi per tick**, dispatch order, jumlah CPU tick, context switch, transisi status, dan status akhir. Contoh untuk 2 thread dengan kuantum 5 tick:

```text
=== PENGUJIAN CPU PREEMPTIVE (ROUND ROBIN) ===
PIT 100 Hz | kuantum 5 tick = 50 ms | 2 thread tanpa yield()
Jejak giliran : AAAAABBBBBAAAAABBBBBAAAAABBBBBAAAAABBBBB
Proses eksekusi:
  tick   1-  5 : A
  tick   6- 10 : B   (switch A->B)
  tick  11- 15 : A   (switch B->A)
  tick  16- 20 : B   (switch A->B)
  tick  21- 25 : A   (switch B->A)
  tick  26- 30 : B   (switch A->B)
  tick  31- 35 : A   (switch B->A)
  tick  36- 40 : B   (switch A->B)
Dispatch order: ABABABAB
CPU tick      : A=20, B=20
Context switch: A=4, B=4 (total 8)
Transisi A    : N>R>U>R>U>R>U>R>U>T
Transisi B    : N>R>U>R>U>R>U>R>U>T
Status akhir  : A=TERMINATED, B=TERMINATED
HASIL: LULUS - giliran bergantian otomatis via IRQ0 + iret.
```

Gunakan **panah atas/bawah** atau **roda mouse** untuk menggulir hasil secara vertikal, serta **panah kiri/kanan** atau **Shift + roda mouse** untuk menggeser baris yang lebih dari 80 kolom. Indikator posisi ditampilkan di **kanan bawah** dengan warna merah. Tekan **Enter** atau **ESC** untuk kembali.

---

## Penyimpanan & Format Snapshot

- Disk yang dipakai: `disk.img` (IDE Primary Master).
- Ukuran sektor: 512 byte.
- Slot A: sektor 1–64.
- Slot B: sektor 65–128.
- Header snapshot (32 byte) berisi:
  - `magic` = `0x4A4B4F53` (`"JKOS"`)
  - `version` = 1
  - `generation` (penentu snapshot terbaru)
  - `dataSize`, `checksum`, dan `commit` marker
- Saat menyimpan, JackOS memilih slot yang lebih lama untuk ditimpa sehingga snapshot sebelumnya tetap aman.
- Saat boot, kedua slot dibaca dan snapshot dengan generation terbaru yang valid akan dimuat.

---

## Lisensi & Hak Cipta

Proyek ini dikembangkan untuk tujuan edukasi pada Tugas Besar mata kuliah Sistem Operasi. Seluruh kode kernel, driver, dan pengujian bebas dipelajari dan digunakan untuk keperluan akademis.

**Tim Pengembang JackOS:**

1. Endrawan Radhitya Ramadhani Saputra — 11251024
2. Carenitha Khairunnisa Setyawati — 11251046
3. Dzaky Icksan Kastara — 11251070
4. Huwaiza Ahmad Azfa — 11251094
