# Convenience wrapper around CMake presets.
PYTHON ?= python3
PORT   ?= build/ttyLOGGER

.PHONY: all test sim firmware size flash integration demo plot clean

all: test firmware

test:                     ## host unit tests (Unity, ASan/UBSan)
	cmake --preset host
	cmake --build --preset host
	ctest --preset host

integration: test         ## end-to-end tests against the simulator (pytest)
	cd tests/integration && $(PYTHON) -m pytest -v

sim: test                 ## run the simulator; UART appears at $(PORT)
	build/host/logger_sim --flash build/host/sim_flash.bin --link $(PORT)

demo: test                ## scripted fault-injection walkthrough
	$(PYTHON) tools/demo.py

firmware:                 ## STM32F103 image: build/stm32/logger.{elf,bin,hex}
	cmake --preset stm32
	cmake --build --preset stm32

size: firmware
	cat build/stm32/logger.size.txt

flash: firmware           ## program via ST-Link + OpenOCD
	cmake --build --preset stm32 --target flash

plot:                     ## dump the log and plot it (simulator or board)
	$(PYTHON) tools/logger_cli.py --port $(PORT) plot --out docs/img/log_plot.png

clean:
	rm -rf build
