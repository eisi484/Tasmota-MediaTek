#pragma once
typedef signed char err_t;
typedef unsigned char u8_t;
err_t tcpip_callback_with_block(void (*)(void*), void*, u8_t);
