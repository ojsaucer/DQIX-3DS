set confirm off
set pagination off
set remotetimeout 900
target remote 127.0.0.1:3334
break *0x037F80C0
continue
printf "\n=== ARM7 at bx lr 0x037F80C0 ===\n"
info registers r0 r1 r2 r3 r4 r5 r12 sp lr pc cpsr
printf "\nwords at 0x037F8000:\n"
x/9xw 0x037F8000
printf "\nword at 0x0380FFFC and 0x03FFFFFC:\n"
x/1xw 0x0380FFFC
x/1xw 0x03FFFFFC
printf "\nWRAMCNT (04000247):\n"
x/1xb 0x04000247
printf "\nfirst 256 bytes of the 03000000 window:\n"
x/64xw 0x03000000
printf "\nfirst 256 bytes of 037F8000 window:\n"
x/64xw 0x037F8000
kill
quit
