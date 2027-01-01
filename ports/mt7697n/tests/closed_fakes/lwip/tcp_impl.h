#pragma once
struct tcp_pcb { struct tcp_pcb* next; int id; };
extern struct tcp_pcb* tcp_tw_pcbs;
void tcp_abort(struct tcp_pcb*);
