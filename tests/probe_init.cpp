// 探针：验证FfiInitialize完整路径（smoke辅助）
#include <cstdio>
extern "C" bool FfiInitialize (const char* rootDirUtf8);
extern "C" void FfiShutdown ();

int main ()
{
    bool ok = FfiInitialize ("D:\\Code\\ClipboardHistoryManager\\frontend\\src-tauri\\target\\release");
    printf ("FfiInitialize = %d\n", ok);
    if ( ok )
    {
        FfiShutdown ();
    }
    return 0;
}
