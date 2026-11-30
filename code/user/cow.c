#include <stdio.h>
#include <ulib.h>

// 分开放在不同页上，写一个变量时其他变量所在的页仍可保持共享。
static volatile int parent_value __attribute__((aligned(4096))) = 11;
static volatile int child_value __attribute__((aligned(4096))) = 21;
static volatile int exit_status __attribute__((aligned(4096))) = -1;

int main(void)
{
    // 先写过这个地址，让父进程在 fork 前已有可写的地址翻译。
    parent_value = 11;
    int child = fork();
    assert(child >= 0);
    if (child == 0)
    {
        assert(parent_value == 11 && child_value == 21);
        child_value = 31;
        int grandchild = fork();
        assert(grandchild >= 0);
        if (grandchild == 0)
        {
            assert(parent_value == 11 && child_value == 31);
            child_value = 32;
            assert(child_value == 32);
            exit(17);
        }

        int status;
        assert(waitpid(grandchild, &status) == 0 && status == 17);
        assert(parent_value == 11 && child_value == 31);
        exit(23);
    }

    parent_value = 12;
    int observer = fork();
    assert(observer >= 0);
    if (observer == 0)
    {
        // 在父进程等待并写回退出码期间，持续检查自己的页内容。
        for (int i = 0; i < 32; i++)
        {
            assert(parent_value == 12 && child_value == 21 && exit_status == -1);
            yield();
        }
        exit(0);
    }

    assert(waitpid(child, (int *)&exit_status) == 0 && exit_status == 23);
    assert(waitpid(observer, NULL) == 0);
    assert(parent_value == 12 && child_value == 21);
    // 其他进程退出后，再写入只剩当前映射的一页。
    child_value = 22;
    assert(child_value == 22);
    cprintf("cow pass.\n");
    return 0;
}
