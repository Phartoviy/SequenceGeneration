#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <atomic>
#include <cmath>

class SequenceGenerator {
private:
    std::string alphabet;
    int length;
    int numThreads;
    std::atomic<uint64_t> counter{0};
    std::mutex outputMutex;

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

    // Рабочая функция потока
    void workerThread(uint64_t totalCombinations) {
        while (true) {
            uint64_t index = counter.fetch_add(1);

            if (index >= totalCombinations) break;

            std::string sequence = generateSequence(index);

            // Вывод с блокировкой
            {
                std::lock_guard<std::mutex> lock(outputMutex);
                std::cout << sequence << std::endl;
            }
        }
    }

public:
    SequenceGenerator(const std::string& alph, int len, int threads)
        : alphabet(alph), length(len), numThreads(threads) {}

    SequenceGenerator(int mode, int len, int threads)
        : alphabet(createAlphabet(mode)), length(len), numThreads(threads) {}

    void generate() {
        if (alphabet.empty()) {
            std::cerr << "Алфавит пуст!" << std::endl;
                return;
        }

        uint64_t totalCombinations = std::pow(alphabet.length(), length);

        std::cout << "Алфавит (" << alphabet.length() << " символов): "
                  << alphabet << std::endl;
        std::cout << "Длина: " << length << std::endl;
            std::cout << "Потоков: " << numThreads << std::endl;
                         std::cout << "Всего комбинаций: " << totalCombinations << std::endl;
                         std::cout << "---\n";

        std::vector<std::thread> threads;

        for (int i = 0; i < numThreads; i++) {
            threads.emplace_back(&SequenceGenerator::workerThread, this, totalCombinations);
        }

        for (auto& t : threads) {
            t.join();
        }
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
