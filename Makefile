# Файл: Makefile
# Описание: Makefile для сборки, установки и удаления проекта CamWatch.
#           Определяет переменные для компилятора, флагов, исходных файлов и директорий установки.

# Компилятор C.
CC=gcc
# Флаги компиляции: -Wall (включить все предупреждения), -g (добавить отладочную информацию).
CFLAGS=-Wall -g
# Флаги линковщика: -ljpeg (линковка с библиотекой libjpeg).
LDFLAGS=-ljpeg

# Имя исходного файла.
SRC=camwatch.c
# Имя исполняемого файла (бинарника).
BINARY=camwatch
# Имя файла unit-службы SystemD.
SERVICE=camwatch.service
# Имя конфигурационного файла.
CONFIG=camwatch.conf

# Директории для установки файлов.
BINARY_DIR=/usr/local/bin
SERVICE_DIR=/etc/systemd/system
CONFIG_DIR=/etc

# Задаем 'phony' цели, чтобы make не путал их с файлами.
.PHONY: all clean install uninstall

# Цель 'all': собирает исполняемый файл.
all: $(BINARY)

# Правило для сборки исполняемого файла из исходника.
$(BINARY): $(SRC)
	$(CC) $(CFLAGS) $(SRC) -o $(BINARY) $(LDFLAGS)

# Цель 'install': устанавливает исполняемый файл, службу systemd и конфигурационный файл.
install: all
	# Установка бинарника с правами 0755 (rwxr-xr-x).
	install -m 0755 $(BINARY) $(BINARY_DIR)
	# Установка unit-службы systemd с правами 0644 (rw-r--r--).
	install -m 0644 $(SERVICE) $(SERVICE_DIR)
	# Установка конфигурационного файла с правами 0644 (rw-r--r--).
	install -m 0644 $(CONFIG) $(CONFIG_DIR)

	# Перезагружаем демоны systemd для обнаружения новой службы.
	systemctl daemon-reload
	# Включаем службу для автозапуска при загрузке системы.
	systemctl enable $(SERVICE)
	# Запускаем службу CamWatch.
	systemctl start $(SERVICE)

# Цель 'uninstall': удаляет установленные файлы и останавливает службу.
uninstall:
	# Останавливаем службу CamWatch.
	systemctl stop $(SERVICE)
	# Отключаем службу CamWatch из автозапуска.
	systemctl disable $(SERVICE)

	# Удаляем конфигурационный файл.
	rm -f $(CONFIG_DIR)/$(CONFIG)
	# Удаляем файл unit-службы systemd.
	rm -f $(SERVICE_DIR)/$(SERVICE)
	# Удаляем исполняемый файл (бинарник).
	rm -f $(BINARY_DIR)/$(BINARY)

	# Перезагружаем демоны systemd после удаления службы.
	systemctl daemon-reload

# Цель 'clean': удаляет скомпилированные объектные и исполняемые файлы.
clean:
	# Удаляем исполняемый файл.
	rm -f $(BINARY)
