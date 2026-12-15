import time


def main() -> None:
    x = 0
    while True:
        for i in range(50000):
            x = (x + i * i) & 0xFFFFFFFF
        time.sleep(0.001)


if __name__ == "__main__":
    main()
