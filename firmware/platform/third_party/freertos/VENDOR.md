# Vendored Third-Party Component: FreeRTOS-Kernel

- **Upstream URL:** `https://github.com/FreeRTOS/FreeRTOS-Kernel`
- **Tag:** `V11.3.3`
- **Commit:** `89592801dd8b73329a7583719b7e3567b50910e5`
- **License:** MIT (`LICENSE.md`)
- **Local Scope:** Kernel C sources (`tasks.c`, `queue.c`, `list.c`, `timers.c`, `event_groups.c`, `stream_buffer.c`), `include/`, `portable/GCC/ARM_CM4_MPU/`, `portable/Common/mpu_wrappers_v2.c`, and `LICENSE.md`. `portable/MemMang/` is intentionally omitted (static allocation only, zero dynamic heap).
- **Deviation Record:** `DEV-107` in `docs/deviations.md` (COTS kernel excluded from MISRA/clang-tidy; `include/FreeRTOSConfig.h` remains in full MISRA/clang-tidy scope).

## Vendored File SHA-256 Manifest (34 files)

```sha256
508a77d2e7b51d98adeed32648ad124b7b30241a8e70b2e72c99f92d8e5874d1  LICENSE.md
13bdbdcf3b4fa73506b334d930732fb22ed8e39f6ef6ebec0ce0b7a9c729ec89  event_groups.c
03c610fd7c2096e43dba727fa265591b6f3992dfbe880bc02a94312504c15118  include/CMakeLists.txt
3630cb374cc2be6591cb9b878be5c794baddebfdea0117424486a5c12e9e4be3  include/FreeRTOS.h
066d67291f5494a57d03b9210db89c49b3f2c5215ec2d9c4d124377c013e9af9  include/StackMacros.h
4e7c2e38b833ab99f11605907a63abd0b6f959cbe4fd7d77886ad2820c579f59  include/atomic.h
e6f13e7efcb939e60e9e0ea5fe863f0a519345435dd896a68670a2a03e7179db  include/croutine.h
4198a19a552918e575f95331d91066b5ee4c90c7ba17e52fd0c834ff10f29107  include/deprecated_definitions.h
3ff1ac9b4dbbed7954f189fc6324dd4de1e5c182f987eab45315c4801988d416  include/event_groups.h
3b9dd83d3a3ae38b3a4ac4a484a6018339a3ddf121f1a40156e8c2592af36a7b  include/list.h
70adf437f3ebf64c83acf87ed7a0a980a9600444bc8322b3b6ffe16de1ced57c  include/message_buffer.h
d921a5a6c382867f60cc06b241d5c13c1e41ffe6b9cb5617d020e1b1a7d544f6  include/mpu_prototypes.h
6210156a842b8f0443de86b0077c02ff776c766b74d8a5d215301caaf20b1256  include/mpu_syscall_numbers.h
1b0f461b393f5bd5f5fbe88fc569f85de04aa056645a31db77cc6cd7c0315845  include/mpu_wrappers.h
a89974bb936fed4ced120b4b3f05a7ae8ea19d95e253a01357797e8263e1c4a2  include/newlib-freertos.h
bffa28d4bf834e2d4101530895958c930a0daa83fa0c7f72879383d26551e8f2  include/picolibc-freertos.h
9732fbd916b6cbc72bb29907d89171be220fa52cd89ea539a598fdf54de4fb3c  include/portable.h
0a13252e22a6c1a9ed3f8f12da723a1369e1a61067b63d78f1c9c3b32d8acea9  include/projdefs.h
3a9553c1af5197fb577c1197e56f8d9a444f97f2b3a569385996a6ac5596506b  include/queue.h
439d0afa889bf4f4d79e40b4869d70adf8ab4243baafe1dcd75a6725380ce2a6  include/semphr.h
70deccf87a25b87f8e1162aa18a08ae61d54284a0cc996797f201beaa275fe66  include/stack_macros.h
b94b83fe91dbc050a71d3a758624b2cf2f9bbdbeb987d1523ec3465cf3418e62  include/stdint.readme
9eaaaf30aa39ccd528018cf05bbcdccc74c6cfe3461c2d86bcc18633ef44ad2d  include/stream_buffer.h
9af0154ac271c9fe2bd167c4ff42b23f411205c9d3744640020e43bdd3d3475a  include/task.h
57d9042218fbeda9cdc6ae83e7984c23158f05d54d9f0ed2505fc19bacaaad17  include/timers.h
af003d6aeed5fa895eba0079995d4d7c9e601ea183b85bd399d5c5bc0c48ae5f  list.c
462f94a4e98715e053499bf5523f5babe44b71b92d3f6dfec7572812fd1836c3  portable/Common/mpu_wrappers_v2.c
9621f9ebafa7ae924816a2ab5e2e6db39ed5d716facb9ac41ecc1b4be311e139  portable/GCC/ARM_CM4_MPU/mpu_wrappers_v2_asm.c
cd5ff09c117bd461c683936792c4fd8cfb2f3d304bd71fd2cad65e3f7ca6c209  portable/GCC/ARM_CM4_MPU/port.c
e8976a0172ab436b3a13fa6d5bb6579daf561f0caad90d62d1b4fa2c88652057  portable/GCC/ARM_CM4_MPU/portmacro.h
7e718c0367d009cc107575c3e316f7d2fc9cd5041f86959882a4d860d5698de2  queue.c
c0c015e829d5b9fad3ddc2aca8d0ebd467c021264b499c90ba816bb0491ad43e  stream_buffer.c
c6a1772899374c392c89435f97d7553fb1456183a5c0bda19ba3cae5ae1c0730  tasks.c
20939bc8e4045845b874e631001d15d206fe3434ed381234d82f1a9ed4853bdd  timers.c
```
