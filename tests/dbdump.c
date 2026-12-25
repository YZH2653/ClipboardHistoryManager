// 查看数据库记录（smoke测试辅助）
#include <stdio.h>
#include <stdlib.h>
#include "sqlite3.h"

// 打印一行记录
static int PrintRow (void* data, int argc, char** argv, char** colNames)
{
    (void)data;
    (void)colNames;
    for ( int i = 0; i < argc; i++ )
    {
        printf ("%s|", argv[i] ? argv[i] : "NULL");
    }
    printf ("\n");
    return 0;
}

int main (int argc, char** argv)
{
    if ( argc < 2 )
    {
        printf ("usage: dbdump <db path> [sql]\n");
        return 1;
    }
    sqlite3* db = NULL;
    if ( sqlite3_open (argv[1], &db) != SQLITE_OK )
    {
        printf ("open failed: %s\n", sqlite3_errmsg (db));
        return 1;
    }
    const char* sql = argc > 2 ? argv[2]
        : "SELECT id, type, substr(content,1,16), timestamp, isPinned FROM records;";
    char* errMsg = NULL;
    sqlite3_exec (db, sql, PrintRow, NULL, &errMsg);
    if ( errMsg )
    {
        printf ("sql failed: %s\n", errMsg);
        sqlite3_free (errMsg);
    }
    sqlite3_close (db);
    return 0;
}
