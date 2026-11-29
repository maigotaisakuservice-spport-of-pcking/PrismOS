/* PrismOS 互換トラック段階 C4 の実証用ソース。
 * 実物の MinGW クロスコンパイラでビルドし、生成された
 * バイナリをそのまま PrismOS 上で動かす。Win32 の
 * CreateThread / CriticalSection / TLS API /
 * WaitForMultipleObjects を使い、ワーカー 2 本が
 * 共有カウンタを 250 回ずつ加算する (合計 500)。
 * TLS の値がスレッドごとに分かれることと、終了
 * コード 101 / 102 を main が照合する。 */
#include <stdio.h>
#include <stdint.h>
#include <windows.h>

static CRITICAL_SECTION cs;
static long counter;
static DWORD tls_idx;

static DWORD WINAPI worker(void *param) {
    long id = (long)(intptr_t)param;
    TlsSetValue(tls_idx, (void *)(uintptr_t)(0xB0 + id));
    for (int i = 0; i < 250; i++) {
        EnterCriticalSection(&cs);
        counter++;
        LeaveCriticalSection(&cs);
    }
    void *v = TlsGetValue(tls_idx);
    if ((uintptr_t)v != (uintptr_t)(0xB0 + id)) {
        return (DWORD)(90 + id);
    }
    return (DWORD)(100 + id);
}

int main(void) {
    printf("mingw thread: up\n");
    tls_idx = TlsAlloc();
    if (tls_idx == TLS_OUT_OF_INDEXES) {
        printf("tls alloc failed\n");
        return 1;
    }
    TlsSetValue(tls_idx, (void *)(uintptr_t)0xA0);
    InitializeCriticalSection(&cs);
    HANDLE h[2];
    DWORD tid[2];
    for (long i = 0; i < 2; i++) {
        h[i] = CreateThread(NULL, 0, worker,
                            (void *)(intptr_t)(i + 1), 0,
                            &tid[i]);
        if (h[i] == NULL) {
            printf("create failed\n");
            return 2;
        }
    }
    DWORD w = WaitForMultipleObjects(2, h, TRUE, INFINITE);
    if (w != WAIT_OBJECT_0) {
        printf("wait failed %lu\n", (unsigned long)w);
        return 3;
    }
    DWORD ec1 = 0, ec2 = 0;
    GetExitCodeThread(h[0], &ec1);
    GetExitCodeThread(h[1], &ec2);
    void *mv = TlsGetValue(tls_idx);
    printf("counter=%ld exits=%lu,%lu tls=%lx\n", counter,
           (unsigned long)ec1, (unsigned long)ec2,
           (unsigned long)(uintptr_t)mv);
    if (counter != 500 || ec1 != 101 || ec2 != 102 ||
        (uintptr_t)mv != 0xA0) {
        printf("mingw thread: FAIL\n");
        return 4;
    }
    printf("mingw thread: ok\n");
    return 5;
}
