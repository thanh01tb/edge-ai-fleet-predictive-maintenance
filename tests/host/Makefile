RING := ../../firmware/components/sample_ring
CFLAGS := -std=c11 -O2 -Wall -Wextra -Werror -I$(RING)/include -pthread

test_sample_ring: test_sample_ring.c $(RING)/sample_ring.c
	$(CC) $(CFLAGS) -o $@ $^

run: test_sample_ring
	./test_sample_ring

clean:
	rm -f test_sample_ring

.PHONY: run clean
