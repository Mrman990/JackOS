#pragma once
enum CpuMode
{
    MODE_USER = 0,
    MODE_KERNEL = 1
};

static CpuMode g_mode = MODE_USER; 

static const char *modeName(CpuMode m)
{
    return m == MODE_KERNEL ? "KERNEL" : "USER";
}

static CpuMode kernel_enter()
{
    CpuMode prev = g_mode;
    g_mode = MODE_KERNEL;
    return prev;
}

static void kernel_leave(CpuMode prev)
{
    g_mode = prev;
}
static bool requireKernel(const char *fn)
{
    if (g_mode == MODE_KERNEL)
        return true;
    console.print("akses ditolak\n", CLR_RED);
    return false;
}
