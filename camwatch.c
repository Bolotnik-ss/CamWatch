#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <time.h>
#include <signal.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <errno.h>
#include <jpeglib.h>

// Файл: camwatch.c
// Описание: Демон для захвата изображений с веб-камеры и сохранения их в формате JPEG.
//          Работает в фоновом режиме, настраивается через конфигурационный файл.

// Значения по умолчанию для пути сохранения и интервала съемки.
#define DEFAULT_PATH "/tmp/snapshots"
#define DEFAULT_INTERVAL 30
// Путь к конфигурационному файлу.
#define CONFIG_FILE "/etc/camwatch.conf"

// Флаг для управления циклом работы демона.
static int running = 1;
// Интервал между снимками в секундах.
static int interval = DEFAULT_INTERVAL;
// Буфер для хранения пути сохранения снимков.
static char save_path[256] = DEFAULT_PATH;

// Обработчик сигналов (SIGINT, SIGTERM) для чистого завершения работы.
void handle_signal(int sig) {
    running = 0;
}

// Функция для демонизации процесса.
// Отсоединяет процесс от управляющего терминала, делает его фоновым.
void daemonize() {
    // Первый fork: порождаем дочерний процесс.
    pid_t pid = fork();
    if (pid < 0) {
        perror("Не удалось выполнить fork");
        exit(EXIT_FAILURE);
    }
    // Родительский процесс завершается.
    if (pid > 0) {
        exit(EXIT_SUCCESS);
    }

    // Создаем новую сессию и становимся лидером сессии.
    if (setsid() < 0) {
        perror("Не удалось создать новую сессию (setsid)");
        exit(EXIT_FAILURE);
    }

    // Игнорируем сигналы SIGCHLD (чтобы не создавать зомби-процессы) и SIGHUP.
    signal(SIGCHLD, SIG_IGN);
    signal(SIGHUP, SIG_IGN);

    // Второй fork: гарантируем, что процесс не является лидером сессии,
    // что предотвращает его получение управляющего терминала.
    pid = fork();
    if (pid < 0) {
        perror("Не удалось выполнить fork");
        exit(EXIT_FAILURE);
    }
    // Родительский процесс (лидер сессии) завершается.
    if (pid > 0) {
        exit(EXIT_SUCCESS);
    }

    // Устанавливаем маску создания файлов в 0, чтобы новые файлы имели полные права.
    umask(0);
    // Меняем текущую рабочую директорию на корень файловой системы.
    chdir("/");

    // Закрываем все открытые файловые дескрипторы (stdin, stdout, stderr и другие).
    for (int x = sysconf(_SC_OPEN_MAX); x >= 0; x--) {
        close(x);
    }
}

// Функция для загрузки конфигурационных параметров из файла.
void load_config() {
    FILE *config_file = fopen(CONFIG_FILE, "r");
    if (!config_file) {
        // Если файл не найден, используем значения по умолчанию и выводим ошибку.
        perror("Не удалось открыть конфигурационный файл, используются значения по умолчанию");
        return;
    }

    char line[256];
    // Читаем файл построчно.
    while (fgets(line, sizeof(line), config_file)) {
        // Удаляем символ новой строки из конца строки.
        line[strcspn(line, "\n")] = '\0';

        // Пропускаем пустые строки и комментарии.
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }

        char key[128], value[128];
        // Парсим строку в формате "ключ = значение".
        if (sscanf(line, "%127s = %127s", key, value) == 2) {
            // Если ключ - "save_path", обновляем путь сохранения.
            if (strcmp(key, "save_path") == 0) {
                strncpy(save_path, value, sizeof(save_path) - 1);
                save_path[sizeof(save_path) - 1] = '\0';
            } else if (strcmp(key, "interval") == 0) {
                // Если ключ - "interval", обновляем интервал.
                interval = atoi(value);
            }
        }
    }

    fclose(config_file);
}

// Функция для сохранения изображения в формате JPEG.
// Принимает буфер с YUYV данными, ширину и высоту изображения.
void save_image_as_jpeg(const void *buffer, size_t width, size_t height) {
    char filename[512];
    time_t now = time(NULL);
    struct tm *t = localtime(&now);

    // Формируем имя файла в формате "save_path/snapshot_YYYYMMDD_HHMMSS.jpg".
    snprintf(filename, sizeof(filename), "%s/snapshot_%04d%02d%02d_%02d%02d%02d.jpg",
             save_path, t->tm_year + 1900, t->tm_mon + 1, t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec);

    FILE *file = fopen(filename, "wb");
    if (!file) {
        perror("Не удалось создать файл для сохранения изображения");
        return;
    }

    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    JSAMPROW row_pointer[1];

    // Инициализация структуры JPEG-сжатия.
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    jpeg_stdio_dest(&cinfo, file);

    // Установка параметров изображения.
    cinfo.image_width = width;
    cinfo.image_height = height;
    cinfo.input_components = 3; // RGB имеет 3 компонента
    cinfo.in_color_space = JCS_RGB;

    jpeg_set_defaults(&cinfo);
    jpeg_start_compress(&cinfo, TRUE);

    // Выделяем память для RGB буфера (конвертация из YUYV).
    unsigned char *rgb_buffer = (unsigned char *)malloc(width * height * 3);
    if (!rgb_buffer) {
        perror("Не удалось выделить память для буфера RGB");
        fclose(file);
        return;
    }

    // Конвертация YUYV в RGB и запись каждой строки в JPEG-файл.
    for (size_t i = 0; i < height; i++) {
        for (size_t j = 0; j < width; j++) {
            size_t yuyv_index = (i * width + j) * 2;
            // YUYV формат: Y0 U0 Y1 V0, где Y0 и Y1 - яркость, U0 и V0 - цветность для двух пикселей.
            // Для простоты возьмем U и V для текущего пикселя (индексы U0 и V0)
            unsigned char Y = ((unsigned char *)buffer)[yuyv_index];
            unsigned char U = ((unsigned char *)buffer)[yuyv_index + 1];
            unsigned char V = ((unsigned char *)buffer)[yuyv_index + 2]; // Здесь должно быть yuyv_index + 3 для Y1, и yuyv_index + 1 для U и yuyv_index + 3 для V.
                                                                          // Однако V4L2 часто возвращает YUYV как последовательность Y, U, Y, V, поэтому Y_i, U_i, Y_{i+1}, V_i
                                                                          // Для каждого пикселя (j) используем Y_j, U_{j/2}, V_{j/2}.
                                                                          // В этом коде, похоже, предполагается, что U и V берутся для пары пикселей.
                                                                          // Корректная конвертация YUYV в RGB более сложна и требует интерполяции.
                                                                          // Текущая реализация может давать смещенные цвета или использовать неверные U/V для каждого Y.
                                                                          // Здесь для простоты предполагается, что U и V применяются к текущему Y.

            // Конвертация YUV в RGB (формулы BT.601, приближенные)
            int C = Y - 16;
            int D = U - 128;
            int E = V - 128;

            int R = (298 * C + 409 * E + 128) >> 8;
            int G = (298 * C - 100 * D - 208 * E + 128) >> 8;
            int B = (298 * C + 516 * D + 128) >> 8;

            // Приведение значений к диапазону [0, 255]
            rgb_buffer[(i * width + j) * 3] = (R < 0) ? 0 : (R > 255) ? 255 : R;
            rgb_buffer[(i * width + j) * 3 + 1] = (G < 0) ? 0 : (G > 255) ? 255 : G;
            rgb_buffer[(i * width + j) * 3 + 2] = (B < 0) ? 0 : (B > 255) ? 255 : B;
        }

        // Записываем одну строку RGB данных в JPEG-файл.
        row_pointer[0] = &rgb_buffer[i * width * 3];
        jpeg_write_scanlines(&cinfo, row_pointer, 1);
    }

    // Завершаем сжатие и освобождаем ресурсы.
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);
    fclose(file);
    free(rgb_buffer);

    printf("Сохранен снимок: %s\n", filename);
}

int main(int argc, char *argv[]) {
    int fd; // Файловый дескриптор видеоустройства.
    struct v4l2_capability cap; // Структура для возможностей устройства.
    struct v4l2_format fmt; // Структура для формата видео.
    struct v4l2_requestbuffers req; // Структура для запроса буферов.
    struct v4l2_buffer buf; // Структура для информации о буфере.
    void *buffer; // Указатель на отображенный в память буфер.
    unsigned int buffer_length; // Длина буфера.

    // Загружаем конфигурацию из файла.
    load_config();

    // Демонизируем процесс, чтобы он работал в фоновом режиме.
    daemonize();

    // Регистрируем обработчики сигналов для чистого завершения.
    signal(SIGINT, handle_signal);
    signal(SIGTERM, handle_signal);

    // Открываем видеоустройство (обычно /dev/video0).
    fd = open("/dev/video0", O_RDWR);
    if (fd == -1) {
        perror("Не удалось открыть видеоустройство");
        exit(EXIT_FAILURE);
    }

    // Запрашиваем возможности устройства.
    if (ioctl(fd, VIDIOC_QUERYCAP, &cap) == -1) {
        perror("Не удалось запросить возможности устройства");
        close(fd);
        exit(EXIT_FAILURE);
    }

    // Настраиваем желаемый формат видео (YUYV, 640x480).
    memset(&fmt, 0, sizeof(fmt));
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = 640;
    fmt.fmt.pix.height = 480;
    fmt.fmt.pix.pixelformat = V4L2_PIX_FMT_YUYV;
    fmt.fmt.pix.field = V4L2_FIELD_INTERLACED;

    // Устанавливаем формат видео.
    if (ioctl(fd, VIDIOC_S_FMT, &fmt) == -1) {
        perror("Не удалось установить формат видео");
        close(fd);
        exit(EXIT_FAILURE);
    }

    // Запрашиваем один буфер для захвата видео.
    memset(&req, 0, sizeof(req));
    req.count = 1;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;

    if (ioctl(fd, VIDIOC_REQBUFS, &req) == -1) {
        perror("Не удалось запросить буферы");
        close(fd);
        exit(EXIT_FAILURE);
    }

    // Запрашиваем информацию о буфере.
    memset(&buf, 0, sizeof(buf));
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = 0;

    if (ioctl(fd, VIDIOC_QUERYBUF, &buf) == -1) {
        perror("Не удалось запросить буфер");
        close(fd);
        exit(EXIT_FAILURE);
    }

    // Отображаем буфер в память процесса (memory map).
    buffer = mmap(NULL, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, buf.m.offset);
    buffer_length = buf.length;

    if (buffer == MAP_FAILED) {
        perror("Не удалось отобразить буфер в память");
        close(fd);
        exit(EXIT_FAILURE);
    }

    // Создаем директорию для сохранения снимков, если она не существует.
    if (mkdir(save_path, 0755) == -1 && errno != EEXIST) {
        perror("Не удалось создать каталог для сохранения");
        munmap(buffer, buffer_length);
        close(fd);
        exit(EXIT_FAILURE);
    }

    // Основной цикл захвата изображений.
    while (running) {
        // Помещаем буфер в очередь для захвата.
        if (ioctl(fd, VIDIOC_QBUF, &buf) == -1) {
            perror("Не удалось поставить буфер в очередь");
            break;
        }

        // Запускаем захват видеопотока.
        if (ioctl(fd, VIDIOC_STREAMON, &buf.type) == -1) {
            perror("Не удалось запустить захват");
            break;
        }

        // Извлекаем заполненный буфер из очереди (ждем захвата кадра).
        if (ioctl(fd, VIDIOC_DQBUF, &buf) == -1) {
            perror("Не удалось извлечь буфер из очереди");
            break;
        }

        // Сохраняем захваченный кадр как JPEG-файл.
        save_image_as_jpeg(buffer, fmt.fmt.pix.width, fmt.fmt.pix.height);

        // Ждем заданный интервал перед следующим снимком.
        sleep(interval);
    }

    // Освобождаем отображенную память и закрываем видеоустройство.
    munmap(buffer, buffer_length);
    close(fd);

    return 0;
}