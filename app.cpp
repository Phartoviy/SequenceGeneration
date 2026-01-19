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
#include <algorithm>

class SequenceGenerator {
private:
    // Алфавит как список UTF-8 "символов" (каждый элемент — один кодпоинт в UTF-8)
    std::vector<std::string> alphabet;
    int length = 0;
    int numThreads = 0;
    int modeFlag = -1;

    std::atomic<uint64_t> counter{0};        // следующий индекс комбинации
    std::atomic<uint64_t> completed{0};      // сколько обработано
    std::atomic<uint64_t> lastReported{0};   // сколько уже было записано в progress

    std::mutex progressMutex;

    // Настройки производительности
    static constexpr uint64_t kChunk = 4096;          // размер пачки на поток (подберите 1024..65536)
    static constexpr uint64_t kReportEvery = 200'000; // как часто писать прогресс (реже = быстрее)

    const std::string progressCsvPath = "generation_progress.csv";
    const std::string statsCsvPath = "generation_stats.csv";

    std::chrono::steady_clock::time_point startTime{};

private:
    // ---- UTF-8 helpers ----
    static std::vector<std::string> splitUtf8Codepoints(const std::string& s) {
        std::vector<std::string> out;
        out.reserve(s.size()); // верхняя оценка

        for (size_t i = 0; i < s.size(); ) {
            unsigned char c = static_cast<unsigned char>(s[i]);
            size_t len = 1;

            if ((c & 0x80) == 0x00) len = 1;            // 0xxxxxxx
            else if ((c & 0xE0) == 0xC0) len = 2;       // 110xxxxx
            else if ((c & 0xF0) == 0xE0) len = 3;       // 1110xxxx
            else if ((c & 0xF8) == 0xF0) len = 4;       // 11110xxx
            else {
                // некорректный байт — положим как есть
                len = 1;
            }

            if (i + len > s.size()) len = 1; // защита от выхода за границы

            out.emplace_back(s.substr(i, len));
            i += len;
        }
        return out;
    }

    static std::string joinAlphabetForPrint(const std::vector<std::string>& a) {
        std::string res;
        for (const auto& ch : a) res += ch;
        return res;
    }

    // ---- Alphabet creation ----
    static std::vector<std::string> createAlphabetTokens(int mode) {
        std::vector<std::string> result;
        result.reserve(200);

        auto addAsciiRange = [&](char from, char to) {
            for (char c = from; c <= to; ++c) result.push_back(std::string(1, c));
        };

        // 1 - digits
        if (mode & 1) addAsciiRange('0', '9');

        // 2 - english lower
        if (mode & 2) addAsciiRange('a', 'z');

        // 4 - english upper
        if (mode & 4) addAsciiRange('A', 'Z');

        // 8 - russian lower (UTF-8)
        if (mode & 8) {
            const std::string ru = u8"абвгдеёжзийклмнопрстуфхцчшщъыьэюя";
            auto tokens = splitUtf8Codepoints(ru);
            result.insert(result.end(), tokens.begin(), tokens.end());
        }

        // 16 - russian upper (UTF-8)
        if (mode & 16) {
            const std::string ru = u8"АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯ";
            auto tokens = splitUtf8Codepoints(ru);
            result.insert(result.end(), tokens.begin(), tokens.end());
        }

        // 32 - specials (ASCII)
        if (mode & 32) {
            const std::string special = "!@#$%^&*()_+-=[]{}|;:',.<>?/`~";
            for (char c : special) result.push_back(std::string(1, c));
        }

        return result;
    }

    // ---- Math helpers ----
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

    void writeProgressCsv(uint64_t done, uint64_t total) {
        const double elapsedSec = std::chrono::duration<double>(
                                      std::chrono::steady_clock::now() - startTime
                                      ).count();
        const double percent = (total > 0)
                                   ? (100.0 * static_cast<double>(done) / static_cast<double>(total))
                                   : 0.0;

        std::lock_guard<std::mutex> lock(progressMutex);

        std::ofstream out(progressCsvPath, std::ios::trunc);
        if (!out) {
            std::error_code ec;
            auto cwd = std::filesystem::current_path(ec);
            std::cerr << "Не удалось открыть '" << progressCsvPath << "' для записи.";
                if (!ec) std::cerr << " Текущая папка: " << cwd;
            std::cerr << "\n";
            return;
        }

        out << nowIso8601Local() << ';'
            << std::fixed << std::setprecision(2) << percent << ';'
            << std::fixed << std::setprecision(2) << elapsedSec << ';'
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
            out << "mode;length;threads;generated;elapsed_sec;\n";
        }

        out << modeFlag << ';'
            << length << ';'
            << numThreads << ';'
            << totalCombinations << ';'
            << std::fixed << std::setprecision(2) << elapsedSec << ';'
            << "\n";
    }

    // Генерация последовательности по индексу (UTF-8 safe)
    std::string generateSequence(uint64_t index) const {
        const uint64_t base = static_cast<uint64_t>(alphabet.size());
        if (base == 0) return {};

        // индексы "цифр" в системе счисления base
        std::vector<size_t> digits(static_cast<size_t>(length), 0);

        for (int pos = length - 1; pos >= 0; --pos) {
            digits[static_cast<size_t>(pos)] = static_cast<size_t>(index % base);
            index /= base;
        }

        std::string result;
        result.reserve(static_cast<size_t>(length) * 2); // примерная оценка
        for (int pos = 0; pos < length; ++pos) {
            result += alphabet[digits[static_cast<size_t>(pos)]];
        }
        return result;
    }

    // Рабочая функция потока: берём пачку, обрабатываем, обновляем completed разом
    void workerThread(uint64_t totalCombinations) {
        while (true) {
            uint64_t start = counter.fetch_add(kChunk, std::memory_order_relaxed);
            if (start >= totalCombinations) break;

            uint64_t end = std::min(start + kChunk, totalCombinations);

            uint64_t localDone = 0;
            for (uint64_t i = start; i < end; ++i) {
                std::string sequence = generateSequence(i);

                // Если нужно выводить — делайте это аккуратно (очень медленно для больших объемов!)
                // std::cout << sequence << "\n";

                ++localDone;
            }

            uint64_t done = completed.fetch_add(localDone, std::memory_order_relaxed) + localDone;

            // Прогресс пишет только один поток: CAS на lastReported
            uint64_t prev = lastReported.load(std::memory_order_relaxed);
            if ((done - prev) >= kReportEvery || done == totalCombinations) {
                if (lastReported.compare_exchange_strong(prev, done, std::memory_order_relaxed)) {
                    writeProgressCsv(done, totalCombinations);
                }
            }
        }
    }

public:
    SequenceGenerator(const std::vector<std::string>& alph, int len, int threads)
        : alphabet(alph), length(len), numThreads(threads) {}

    SequenceGenerator(int mode, int len, int threads)
        : alphabet(createAlphabetTokens(mode)), length(len), numThreads(threads), modeFlag(mode) {}

    void generate() {
        if (alphabet.empty()) {
            std::cerr << "Алфавит пуст!\n";
            return;
        }
        if (length <= 0) {
            std::cerr << "Длина должна быть > 0\n";
            return;
        }
        if (numThreads <= 0) {
            numThreads = static_cast<int>(std::thread::hardware_concurrency());
            if (numThreads <= 0) numThreads = 1;
        }

        bool overflow = false;
        uint64_t totalCombinations = ipow_u64(static_cast<uint64_t>(alphabet.size()), length, overflow);
        if (overflow) {
            std::cerr << "Предупреждение: количество комбинаций не помещается в uint64_t (переполнение).\n";
            totalCombinations = static_cast<uint64_t>(
                std::pow(static_cast<double>(alphabet.size()), static_cast<double>(length))
                );
        }

        std::cout << "Алфавит (" << alphabet.size() << " символов): "
                  << joinAlphabetForPrint(alphabet) << "\n";
        std::cout << "Длина: " << length << "\n";
                std::cout << "Потоков: " << numThreads << "\n";
            std::cout << "Всего комбинаций: " << totalCombinations << "\n";
                    std::cout << "---\n";

        {
            std::error_code ec;
            auto cwd = std::filesystem::current_path(ec);
            if (!ec) std::cout << "Рабочая папка: " << cwd << "\n";
                    std::cout << "Файл прогресса: " << progressCsvPath << "\n";
                        std::cout << "Файл статистики: " << statsCsvPath << "\n";
                                 std::cout << "---\n";
        }

        // Сброс счетчиков
        counter.store(0, std::memory_order_relaxed);
        completed.store(0, std::memory_order_relaxed);
        lastReported.store(0, std::memory_order_relaxed);

        startTime = std::chrono::steady_clock::now();
        writeProgressCsv(0, totalCombinations);

        std::vector<std::thread> threads;
        threads.reserve(static_cast<size_t>(numThreads));
        for (int i = 0; i < numThreads; ++i) {
            threads.emplace_back(&SequenceGenerator::workerThread, this, totalCombinations);
        }

        for (auto& t : threads) t.join();

        const double elapsedSec = std::chrono::duration<double>(
                                      std::chrono::steady_clock::now() - startTime
                                      ).count();

        appendStatsCsv(totalCombinations, elapsedSec);

        // финальная запись прогресса на всякий случай
        writeProgressCsv(totalCombinations, totalCombinations);
    }

    static void printModes() {
        std::cout << "Доступные режимы (битовые флаги):\n";
        std::cout << "  1  - Цифры (0-9)\n";
        std::cout << "  2  - Английские строчные (a-z)\n";
        std::cout << "  4  - Английские заглавные (A-Z)\n";
        std::cout << "  8  - Русские строчные (а-я)\n";
        std::cout << "  16 - Русские заглавные (А-Я)\n";
        std::cout << "  32 - Спецсимволы (!@#$...)\n";
        std::cout << "\nПримеры:\n";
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
        std::cout << "Использование: " << argv[0] << " <режим> <длина> <потоки>\n\n";
        SequenceGenerator::printModes();
        return 1;
    }

    int mode = std::stoi(argv[1]);
    int length = std::stoi(argv[2]);
    int threads = std::stoi(argv[3]);

    if (threads <= 0) {
        threads = static_cast<int>(std::thread::hardware_concurrency());
        if (threads <= 0) threads = 1;
        std::cout << "Используется " << threads << " потоков (авто)\n";
    }

    SequenceGenerator generator(mode, length, threads);
    generator.generate();
    return 0;
}
