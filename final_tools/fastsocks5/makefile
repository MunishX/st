CC = gcc
CFLAGS = -Wall -Werror -Wpedantic -lpthread

fastsocks5 : fastsocks5.c
	$(CC) $(CFLAGS) -o fastsocks5 fastsocks5.c

.PHONY : clean
clean :
	rm -f fastsocks5
