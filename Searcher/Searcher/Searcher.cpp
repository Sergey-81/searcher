#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <sstream>
#include <pqxx/pqxx>
#include <fstream>
#include <map>

// ------------------------------------------------------------
// Чтение config.ini (упрощённая версия, без секций)
// ------------------------------------------------------------
std::map<std::string, std::string> readConfigSimple(const std::string& filename) {
    std::map<std::string, std::string> config;
    std::ifstream file(filename);

    if (!file.is_open()) {
        return config;
    }

    std::string line;
    while (std::getline(file, line)) {
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        line = line.substr(start);

        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;

        size_t eq = line.find('=');
        if (eq != std::string::npos) {
            std::string key = line.substr(0, eq);
            std::string value = line.substr(eq + 1);

            key.erase(0, key.find_first_not_of(" \t"));
            key.erase(key.find_last_not_of(" \t") + 1);
            value.erase(0, value.find_first_not_of(" \t"));
            value.erase(value.find_last_not_of(" \t") + 1);

            config[key] = value;
        }
    }

    return config;
}

int main() {
    system("chcp 65001 > nul");
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);

    // Путь к config.ini
    std::string configPath = "config.ini";

    // Проверяем, есть ли файл в папке с проектом
    std::ifstream test(configPath);
    if (!test.is_open()) {
        configPath = "../config.ini";
        std::ifstream test2(configPath);
        if (!test2.is_open()) {
            std::cout << "Не удалось найти config.ini" << std::endl;
            std::cin.get();
            return 0;
        }
    }
    test.close();

    auto config = readConfigSimple(configPath);
    if (config.empty()) {
        std::cout << "Не удалось прочитать config.ini" << std::endl;
        std::cin.get();
        return 0;
    }

    // Читаем параметры БД
    std::string dbHost = config["host"];
    std::string dbPort = config["port"];
    std::string dbName = config["dbname"];
    std::string dbUser = config["user"];
    std::string dbPass = config["password"];

    std::string connStr = "host=" + dbHost +
        " port=" + dbPort +
        " dbname=" + dbName +
        " user=" + dbUser +
        " password=" + dbPass;

    try {
        pqxx::connection conn(connStr);

        if (!conn.is_open()) {
            std::cout << "Ошибка подключения к БД" << std::endl;
            std::cin.get();
            return 0;
        }

        // ============================================================
        // СОЗДАНИЕ ТАБЛИЦ ПРИ ПЕРВОМ ЗАПУСКЕ
        // ============================================================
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
        }
        // ============================================================

        std::cout << "ПОИСКОВАЯ СИСТЕМА" << std::endl;
        std::cout << "Введите слова через пробел (не более 4): ";

        std::string input;
        std::getline(std::cin, input);

        std::vector<std::string> queryWords;
        std::string word;
        for (char ch : input) {
            if (ch == ' ') {
                if (!word.empty()) {
                    queryWords.push_back(word);
                    word.clear();
                }
            }
            else {
                word += ch;
            }
        }
        if (!word.empty()) {
            queryWords.push_back(word);
        }

        if (queryWords.empty()) {
            std::cout << "Запрос пуст" << std::endl;
            std::cin.get();
            return 0;
        }

        if (queryWords.size() > 4) {
            std::cout << "Слишком много слов (максимум 4)" << std::endl;
            std::cin.get();
            return 0;
        }

        std::string sql = "SELECT d.file_path, SUM(o.frequency) as relevance "
            "FROM documents d "
            "JOIN occurrences o ON d.id = o.doc_id "
            "JOIN words w ON o.word_id = w.id "
            "WHERE w.word IN (";

        for (size_t i = 0; i < queryWords.size(); i++) {
            if (i > 0) sql += ", ";
            sql += "'" + queryWords[i] + "'";
        }
        sql += ") ";
        sql += "GROUP BY d.id, d.file_path ";
        sql += "HAVING COUNT(DISTINCT w.id) = " + std::to_string(queryWords.size()) + " ";
        sql += "ORDER BY relevance DESC ";
        sql += "LIMIT 10;";

        pqxx::work txn(conn);
        pqxx::result res = txn.exec(sql);

        if (res.empty()) {
            std::cout << "Результатов не найдено" << std::endl;
        }
        else {
            std::cout << "Результаты поиска:" << std::endl;
            for (const auto& row : res) {
                std::string filePath = row[0].as<std::string>();
                int relevance = row[1].as<int>();
                std::cout << "- " << filePath << " (релевантность: " << relevance << ")" << std::endl;
            }
        }

    }
    catch (const std::exception& e) {
        std::cerr << "ОШИБКА: " << e.what() << std::endl;
    }

    std::cout << "Нажми Enter для выхода...";
    std::cin.get();
    return 0;
}