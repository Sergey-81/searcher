#include <windows.h>
#include <iostream>
#include <string>
#include <map>
#include <pqxx/pqxx>
#include <filesystem>
#include <vector>
#include <fstream>
#include <sstream>
#include <cctype>
#include <future>
#include <mutex>
#include <atomic>

// ------------------------------------------------------------
// 1. Чтение config.ini (новая, упрощённая версия)
// ------------------------------------------------------------
std::map<std::string, std::string> readConfigSimple(const std::string& filename) {
    std::map<std::string, std::string> config;
    std::ifstream file(filename);

    if (!file.is_open()) {
        std::cout << "Не удалось открыть config.ini" << std::endl;
        return config;
    }

    std::string line;
    while (std::getline(file, line)) {
        // Удаляем пробелы в начале и конце
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        line = line.substr(start);

        // Пропускаем комментарии и пустые строки
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;

        // Ищем знак '='
        size_t eq = line.find('=');
        if (eq != std::string::npos) {
            std::string key = line.substr(0, eq);
            std::string value = line.substr(eq + 1);

            // Удаляем пробелы вокруг ключа и значения
            key.erase(0, key.find_first_not_of(" \t"));
            key.erase(key.find_last_not_of(" \t") + 1);
            value.erase(0, value.find_first_not_of(" \t"));
            value.erase(value.find_last_not_of(" \t") + 1);

            config[key] = value;
        }
    }

    return config;
}

// ------------------------------------------------------------
// 2. Чтение файла
// ------------------------------------------------------------
std::string readFileBytes(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file.is_open()) {
        return "";
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

// ------------------------------------------------------------
// 3. Очистка текста
// ------------------------------------------------------------
std::string cleanTextSimple(const std::string& text) {
    std::string result;

    for (size_t i = 0; i < text.size(); ) {
        unsigned char ch = text[i];

        if (i == 0 && ch == 0xEF && text.size() > 2 &&
            (unsigned char)text[i + 1] == 0xBB &&
            (unsigned char)text[i + 2] == 0xBF) {
            i += 3;
            continue;
        }

        if (ch >= 0xD0 && ch <= 0xD1 && i + 1 < text.size()) {
            unsigned char ch2 = text[i + 1];
            if (ch2 >= 0x80 && ch2 <= 0xBF) {
                result += ch;
                result += ch2;
                i += 2;
                continue;
            }
        }

        if (ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') {
            if (!result.empty() && result.back() != ' ') {
                result += ' ';
            }
            i++;
            continue;
        }

        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z')) {
            result += std::tolower(ch);
            i++;
            continue;
        }

        if (ch >= '0' && ch <= '9') {
            result += ch;
            i++;
            continue;
        }

        i++;
    }

    while (!result.empty() && result.back() == ' ') {
        result.pop_back();
    }

    return result;
}

// ------------------------------------------------------------
// 4. MAIN
// ------------------------------------------------------------
int main() {
    SetConsoleCP(1251);
    SetConsoleOutputCP(1251);

    // Путь к config.ini
    std::string configPath = "config.ini";

    // Проверяем, есть ли файл в папке с проектом
    std::ifstream test(configPath);
    if (!test.is_open()) {
        // Если нет, пробуем в папке выше
        configPath = "../config.ini";
        std::ifstream test2(configPath);
        if (!test2.is_open()) {
            std::cout << "Не удалось найти config.ini" << std::endl;
            std::cout << "Убедитесь, что файл config.ini находится в папке с проектом." << std::endl;
            std::cin.get();
            return 0;
        }
    }
    test.close();

    // Читаем конфиг
    auto config = readConfigSimple(configPath);
    if (config.empty()) {
        std::cout << "Не удалось прочитать config.ini" << std::endl;
        std::cin.get();
        return 0;
    }

    // Читаем параметры (теперь без секций - просто ключ=значение)
    std::string rootDir = config["root_directory"];
    std::string extensions = config["extensions"];
    int threads = std::stoi(config["threads"]);
    std::string dbHost = config["host"];
    std::string dbPort = config["port"];
    std::string dbName = config["dbname"];
    std::string dbUser = config["user"];
    std::string dbPass = config["password"];

    // Вывод для проверки
    std::cout << "Параметры индексации:" << std::endl;
    std::cout << "  Папка: " << rootDir << std::endl;
    std::cout << "  Расширения: " << extensions << std::endl;
    std::cout << "  Потоков: " << threads << std::endl;
    std::cout << "Параметры БД:" << std::endl;
    std::cout << "  Хост: " << dbHost << std::endl;
    std::cout << "  Порт: " << dbPort << std::endl;
    std::cout << "  База: " << dbName << std::endl;
    std::cout << "  Пользователь: " << dbUser << std::endl;
    std::cout << "  Пароль: " << dbPass << std::endl;

    // Разбираем расширения
    std::vector<std::string> extList;
    std::string ext;
    for (char ch : extensions) {
        if (ch == ',') {
            if (!ext.empty()) {
                extList.push_back(ext);
                ext.clear();
            }
        }
        else {
            ext += ch;
        }
    }
    if (!ext.empty()) {
        extList.push_back(ext);
    }

    // Проверяем папку
    if (!std::filesystem::exists(rootDir) || !std::filesystem::is_directory(rootDir)) {
        std::cout << "Ошибка: папка " << rootDir << " не существует" << std::endl;
        std::cin.get();
        return 0;
    }

    try {
        // --- ПОДКЛЮЧЕНИЕ К БД ---
        std::string connStr = "host=" + dbHost +
            " port=" + dbPort +
            " dbname=" + dbName +
            " user=" + dbUser +
            " password=" + dbPass;

        pqxx::connection conn(connStr);

        if (!conn.is_open()) {
            std::cout << "Ошибка подключения к БД" << std::endl;
            std::cin.get();
            return 0;
        }
        std::cout << "Подключено к БД!" << std::endl;

        // --- СОЗДАНИЕ ТАБЛИЦ ---
        {
            pqxx::work createTxn(conn);
            createTxn.exec(R"(
                CREATE TABLE IF NOT EXISTS documents (
                    id SERIAL PRIMARY KEY,
                    file_path TEXT NOT NULL UNIQUE
                )
            )");
            createTxn.exec(R"(
                CREATE TABLE IF NOT EXISTS words (
                    id SERIAL PRIMARY KEY,
                    word TEXT NOT NULL UNIQUE
                )
            )");
            createTxn.exec(R"(
                CREATE TABLE IF NOT EXISTS occurrences (
                    doc_id INTEGER REFERENCES documents(id) ON DELETE CASCADE,
                    word_id INTEGER REFERENCES words(id) ON DELETE CASCADE,
                    frequency INTEGER NOT NULL,
                    PRIMARY KEY (doc_id, word_id)
                )
            )");
            createTxn.commit();
            std::cout << "Таблицы созданы (или уже существуют)" << std::endl;
        }

        // --- СБОР ФАЙЛОВ ---
        std::vector<std::string> files;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(rootDir)) {
            if (entry.is_regular_file()) {
                std::string fileExt = entry.path().extension().string();
                if (!fileExt.empty() && fileExt[0] == '.') {
                    fileExt = fileExt.substr(1);
                }

                for (const auto& allowed : extList) {
                    if (fileExt == allowed) {
                        files.push_back(entry.path().string());
                        break;
                    }
                }
            }
        }

        std::cout << "Найдено файлов для индексации: " << files.size() << std::endl;

        if (files.empty()) {
            std::cout << "Нет файлов для индексации" << std::endl;
            std::cin.get();
            return 0;
        }

        // --- МНОГОПОТОЧНАЯ ИНДЕКСАЦИЯ ---
        std::atomic<int> indexed(0);
        std::mutex coutMutex;
        std::vector<std::future<void>> futures;

        for (const auto& filePath : files) {
            futures.push_back(std::async(std::launch::async, [&, filePath, connStr]() {
                std::string content = readFileBytes(filePath);
                if (content.empty()) return;

                std::string cleaned = cleanTextSimple(content);

                std::vector<std::string> words;
                std::string word;
                for (char ch : cleaned) {
                    if (ch == ' ') {
                        if (!word.empty()) {
                            words.push_back(word);
                            word.clear();
                        }
                    }
                    else {
                        word += ch;
                    }
                }
                if (!word.empty()) {
                    words.push_back(word);
                }

                if (words.empty()) return;

                std::vector<std::pair<std::string, int>> freq;
                for (size_t i = 0; i < words.size(); i++) {
                    int count = 1;
                    for (size_t j = i + 1; j < words.size(); j++) {
                        if (words[i] == words[j]) {
                            count++;
                            words.erase(words.begin() + j);
                            j--;
                        }
                    }
                    freq.push_back({ words[i], count });
                }

                try {
                    pqxx::connection connLocal(connStr);
                    pqxx::work txn(connLocal);

                    int docId = 0;
                    std::string query = "INSERT INTO documents (file_path) VALUES ('" + filePath + "') ON CONFLICT (file_path) DO UPDATE SET file_path = EXCLUDED.file_path RETURNING id";
                    pqxx::result res = txn.exec(query);

                    if (!res.empty()) {
                        docId = res[0][0].as<int>();
                    }
                    else {
                        query = "SELECT id FROM documents WHERE file_path = '" + filePath + "'";
                        res = txn.exec(query);
                        if (!res.empty()) {
                            docId = res[0][0].as<int>();
                        }
                    }

                    if (docId > 0) {
                        query = "DELETE FROM occurrences WHERE doc_id = " + std::to_string(docId);
                        txn.exec(query);

                        int added = 0;
                        for (auto& p : freq) {
                            if (p.first.length() < 3 || p.first.length() > 32) continue;

                            int wordId = 0;
                            query = "INSERT INTO words (word) VALUES ('" + p.first + "') ON CONFLICT (word) DO NOTHING RETURNING id";
                            res = txn.exec(query);

                            if (!res.empty()) {
                                wordId = res[0][0].as<int>();
                            }
                            else {
                                query = "SELECT id FROM words WHERE word = '" + p.first + "'";
                                res = txn.exec(query);
                                if (!res.empty()) {
                                    wordId = res[0][0].as<int>();
                                }
                            }

                            if (wordId > 0) {
                                query = "INSERT INTO occurrences (doc_id, word_id, frequency) VALUES (" +
                                    std::to_string(docId) + ", " +
                                    std::to_string(wordId) + ", " +
                                    std::to_string(p.second) + ")";
                                txn.exec(query);
                                added++;
                            }
                        }

                        txn.commit();
                        indexed++;

                        std::lock_guard<std::mutex> lock(coutMutex);
                        std::cout << "  Индексирован: " << filePath << " (" << freq.size() << " слов)" << std::endl;
                    }
                }
                catch (const std::exception& e) {
                    std::lock_guard<std::mutex> lock(coutMutex);
                    std::cerr << "Ошибка при индексации " << filePath << ": " << e.what() << std::endl;
                }
                }));

            if (futures.size() >= (size_t)threads) {
                for (auto& f : futures) {
                    f.get();
                }
                futures.clear();
            }
        }

        for (auto& f : futures) {
            f.get();
        }

        std::cout << "Индексация завершена. Обработано файлов: " << indexed.load() << std::endl;

    }
    catch (const std::exception& e) {
        std::cerr << "ОШИБКА: " << e.what() << std::endl;
    }

    std::cout << "Нажми Enter для выхода...";
    std::cin.get();
    return 0;
}