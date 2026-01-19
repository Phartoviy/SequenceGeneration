#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <chrono>
#include <ctime>
#include <sstream>
#include <limits>
#include <filesystem>

class SequenceGenerator {
private:
    std::string alphabet;
    int length;
    int numThreads;
    int modeFlag = -1; // для логирования (если генерация по режиму)

    std::atomic<uint64_t> counter{0};
    std::atomic<uint64_t> completed{0};
    std::mutex outputMutex;
    std::mutex progressMutex;

    static constexpr uint64_t kReportEvery = 10'000;
    const std::string progressCsvPath = "generation_progress.csv";
    const std::string statsCsvPath = "generation_stats.csv";

    std::chrono::steady_clock::time_point startTime{};

    // Создание алфавита по режиму
    std::string createAlphabet(int mode) {
        std::string result;

        // Цифры
        if (mode & 1) {
            for (char c = '0'; c <= '9'; c++) result += c;
        }

        // Английские строчные
        if (mode & 2) {
            for (char c = 'a'; c <= 'z'; c++) result += c;
        }

        // Английские заглавные
        if (mode & 4) {
            for (char c = 'A'; c <= 'Z'; c++) result += c;
        }

        // Русские строчные
        if (mode & 8) {
            std::string russian = "абвгдеёжзийклмнопрстуфхцчшщъыьэюя";
            result += russian;
        }

        // Русские заглавные
        if (mode & 16) {
            std::string russianBig = "АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ";
            result += russianBig;
        }

        // Спецсимволы
        if (mode & 32) {
            std::string special = "!@#$%^&*()_+-=[]{}|;:',.<>?/`~";
            result += special;
        }

        return result;
    }

    // Генерация последовательности по индексу
    std::string generateSequence(uint64_t index) {
        std::string result(length, alphabet[0]);
        int base = alphabet.length();

        for (int i = length - 1; i >= 0; i--) {
            result[i] = alphabet[index % base];
            index /= base;
        }

        return result;
    }

    // Безопасное целочисленное возведение в степень (с детектором переполнения)
    static uint64_t ipow_u64(uint64_t base, int exp, bool& overflow) {
        overflow = false;
        __int128 acc = 1;
        for (int i = 0; i < exp; ++i) {
            acc *= static_cast<__int128>(base);
            if (acc > static_cast<__int128>(std::numeric_limits<uint64_t>::max())) {
                overflow = true;
                return 0;
            }
        }
        return static_cast<uint64_t>(acc);
    }

    static std::string nowIso8601Local() {
        std::time_t t = std::time(nullptr);
        std::tm tm{};
#if defined(_WIN32)
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        std::ostringstream oss;
        oss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
        return oss.str();
    }

    // Прогресс пишется "в чистый файл": каждый отчёт полностью перезаписывает файл,
    // так что внутри всегда ровно одна строка с актуальным прогрессом.
    void writeProgressCsv(uint64_t done, uint64_t total) {
        const double elapsedSec = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - startTime
        ).count();
        const double percent = (total > 0) ? (100.0 * static_cast<double>(done) / static_cast<double>(total)) : 0.0;

        std::lock_guard<std::mutex> lock(progressMutex);

        // Важно: ios::trunc затирает всё содержимое файла.
        std::ofstream out(progressCsvPath, std::ios::trunc);
        if (!out) {
            // Если файл не создаётся/не открывается, почти всегда причина — рабочая папка без прав на запись
            // или неожиданная текущая директория (например, IDE запускает из другой папки).
            std::error_code ec;
            auto cwd = std::filesystem::current_path(ec);
            std::cerr << "Не удалось открыть '" << progressCsvPath << "' для записи (progress).";
            if (!ec) std::cerr << " Текущая папка: " << cwd;
            std::cerr << "\n";
            return;
        }

        // Одна строка CSV (без заголовка), всегда актуальное состояние.
        out << nowIso8601Local() << ';'
            << done << ';'
            << total << ';'
            << std::fixed << std::setprecision(2) << percent << ';'
            << "\n";
    }

    void appendStatsCsv(uint64_t totalCombinations, double elapsedSec) {
        bool needHeader = false;
        {
            std::ifstream in(statsCsvPath, std::ios::binary);
            needHeader = !in.good() || in.peek() == std::ifstream::traits_type::eof();
        }

        std::ofstream out(statsCsvPath, std::ios::app);
        if (!out) {
            std::cerr << "Не удалось открыть " << statsCsvPath << " для записи\n";
            return;
        }
        if (needHeader) {
            out << "mode;generated;elapsed_sec;\n";
        }

        // Требуемый формат:
        // Режим работы; количество сгенерированных комбинаций; время выполнения(в секундах с точностью до 2 знаков после запятой);
        out << modeFlag << ';'
            << totalCombinations << ';'
            << std::fixed << std::setprecision(2) << elapsedSec << ';'
            << "\n";
    }

    // Рабочая функция потока
    void workerThread(uint64_t totalCombinations) {
        while (true) {
            uint64_t index = counter.fetch_add(1);

            if (index >= totalCombinations) break;

            std::string sequence = generateSequence(index);

            // Вывод с блокировкой
            {
                //std::lock_guard<std::mutex> lock(outputMutex);
                //std::cout << sequence << std::endl;
            }

            const uint64_t done = completed.fetch_add(1) + 1;
            if (done % kReportEvery == 0 || done == totalCombinations) {
                writeProgressCsv(done, totalCombinations);
            }
        }
    }

public:
    SequenceGenerator(const std::string& alph, int len, int threads)
        : alphabet(alph), length(len), numThreads(threads) {}

    SequenceGenerator(int mode, int len, int threads)
        : alphabet(createAlphabet(mode)), length(len), numThreads(threads), modeFlag(mode) {}

    void generate() {
        if (alphabet.empty()) {
            std::cerr << "Алфавит пуст!" << std::endl;
                return;
        }

        bool overflow = false;
        uint64_t totalCombinations = ipow_u64(static_cast<uint64_t>(alphabet.length()), length, overflow);
        if (overflow) {
            std::cerr << "Предупреждение: количество комбинаций не помещается в uint64_t (переполнение).\n";
            std::cerr << "Прогресс и итоговая статистика будут некорректны для очень больших значений.\n";
            // fallback на double (приблизительно)
            totalCombinations = static_cast<uint64_t>(std::pow(static_cast<double>(alphabet.length()), length));
        }

        std::cout << "Алфавит (" << alphabet.length() << " символов): "
                  << alphabet << std::endl;
        std::cout << "Длина: " << length << std::endl;
            std::cout << "Потоков: " << numThreads << std::endl;
                         std::cout << "Всего комбинаций: " << totalCombinations << std::endl;
                         std::cout << "---\n";

        // Покажем, где именно программа будет создавать CSV-файлы (важно при запуске из IDE/планировщика).
        {
            std::error_code ec;
            auto cwd = std::filesystem::current_path(ec);
            if (!ec) {
                std::cout << "Рабочая папка: " << cwd << std::endl;
            }
            std::cout << "Файл прогресса: " << progressCsvPath << std::endl;
            std::cout << "Файл статистики: " << statsCsvPath << std::endl;
            std::cout << "---\n";
        }

        startTime = std::chrono::steady_clock::now();
        writeProgressCsv(0, totalCombinations);

        std::vector<std::thread> threads;

        for (int i = 0; i < numThreads; i++) {
            threads.emplace_back(&SequenceGenerator::workerThread, this, totalCombinations);
        }

        for (auto& t : threads) {
            t.join();
        }

        const double elapsedSec = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - startTime
        ).count();
        appendStatsCsv(totalCombinations, elapsedSec);
    }

    static void printModes() {
        std::cout << "Доступные режимы (битовые флаги):\n";
        std::cout << "  1  - Цифры (0-9)\n";
        std::cout << "  2  - Английские строчные (a-z)\n";
        std::cout << "  4  - Английские заглавные (A-Z)\n";
        std::cout << "  8  - Русские строчные (а-я)\n";
        std::cout << "  16 - Русские заглавные (А-Я)\n";
        std::cout << "  32 - Спецсимволы (!@#$...)\n";
        std::cout << "\nПримеры комбинаций:\n";
        std::cout << "  1   - только цифры\n";
        std::cout << "  3   - цифры + англ. строчные\n";
        std::cout << "  7   - цифры + англ. строчные + англ. заглавные\n";
        std::cout << "  63  - все символы\n";
        std::cout << "  32  - только спецсимволы\n";
        std::cout << "  34  - англ. строчные + спецсимволы\n";
    }
};

int main(int argc, char* argv[]) {
    if (argc != 4) {
        std::cout << "Использование: " << argv[0]
                  << " <режим> <длина> <потоки>\n\n";
        SequenceGenerator::printModes();
        return 1;
    }

    int mode = std::stoi(argv[1]);
    int length = std::stoi(argv[2]);
    int threads = std::stoi(argv[3]);

    if (threads <= 0) {
        threads = std::thread::hardware_concurrency();
        std::cout << "Используется " << threads << " потоков (авто)\n";
    }

    SequenceGenerator generator(mode, length, threads);
    generator.generate();

    return 0;
}
