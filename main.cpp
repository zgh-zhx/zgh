#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <iostream>
#include <string>
#include <vector>
#include <iomanip>
#include <cstdlib>
#include <cstring>
#include "csv_reader.h"
#include "dataset.h"
#include "stats_calculator.h"
#include "elo_predictor.h"
#include "poisson_predictor.h"
#include "logistic_predictor.h"
#include "evaluator.h"
#include "today_predictor.h"
#include "enhanced_predictor.h"
#include "dongqiudi_client.h"
#include "web_client.h"

void printUsage(const char* prog) {
    std::cout << "Usage:\n";
    std::cout << "  " << prog << " <data.csv> <team>                                   : Show team stats\n";
    std::cout << "  " << prog << " <data.csv> --predict <home> <away> [options]        : Predict a match\n";
    std::cout << "  " << prog << " <data.csv> --evaluate [options]                     : Evaluate models\n";
    std::cout << "  " << prog << " <data.csv> --today [options]                        : Predict today's matches\n\n";
    std::cout << "Options for --predict:\n";
    std::cout << "  --model elo|poisson|logistic|enhanced  (default: elo)\n";
    std::cout << "  --odds <home> <draw> <away>   (only for logistic, otherwise use average)\n\n";
    std::cout << "Options for --evaluate:\n";
    std::cout << "  --model elo|poisson|logistic  (default: elo)\n";
    std::cout << "  --cv <k>                      (k-fold cross validation, default: 5)\n\n";
    std::cout << "Options for --today:\n";
    std::cout << "  --model elo|poisson|enhanced  (default: elo)\n";
    std::cout << "  --demo <file.json>            (use local fixture file instead of live data)\n";
    std::cout << "  Default: auto-fetch from 竞彩网, fallback to demo\n";
}

void testDongqiudi(const std::string& team) {
    std::cout << "[TEST] 测试球队: " << team << "\n";
    std::vector<std::string> teams = DongqiudiClient::getAvailableTeams();
    std::cout << "[TEST] 可用球队数量: " << teams.size() << "\n";

    bool found = false;
    for (const auto& t : teams) {
        if (t == team) { found = true; break; }
    }
    if (!found) {
        std::cout << "[TEST] 未找到精确匹配 '" << team << "'\n";
        std::cout << "[TEST] 检查是否有近似匹配:\n";
        for (const auto& t : teams) {
            if (t.find(team) != std::string::npos || team.find(t) != std::string::npos) {
                std::cout << "  -> '" << t << "'\n";
            }
        }
        std::cout << "\n[TEST] 所有可用球队 (共 " << teams.size() << " 个):\n";
        for (const auto& t : teams) {
            std::cout << "  " << t << "\n";
        }
        return;
    }

    std::cout << "[TEST] 找到球队 '" << team << "'\n";
    std::cout << "[TEST] 正在获取球队信息...\n";
    TeamInfo info = DongqiudiClient::fetchTeamInfo(team);
    std::string err = DongqiudiClient::getLastError();
    if (!err.empty()) {
        std::cout << "[TEST] 错误: " << err << "\n";
    } else {
        std::cout << "[TEST] 联赛: " << info.league << "\n";
        std::cout << "[TEST] 教练: " << info.manager << "\n";
        std::cout << "[TEST] squad人数: " << info.squad.size() << "\n";
        std::cout << "[TEST] 伤病人数: " << info.injured_players.size() << "\n";
    }
    std::cout << "\n";
}

void dumpDongqiudiHtml(const std::string& team) {
    try {
    std::string team_id = DongqiudiClient::findTeamId(team);
    if (team_id.empty()) {
        std::cout << "[DUMP] 未找到球队ID: " << team << "\n";
        return;
    }

    std::cout << "[DUMP] 球队ID: " << team_id << "\n";
    std::cout << "[DUMP] --- 尝试 HTML 页面 ---\n";
    std::string url = "https://www.dongqiudi.com/team/" + team_id + ".html";
    std::cout << "[DUMP] URL: " << url << "\n";
    std::string html = WebClient::fetch(url);
    std::cout << "[DUMP] HTML大小: " << html.size() << " 字节\n";

    if (!html.empty()) {
        const char* markers[] = {
            "teamMemberData:",
            "playerListData:",
            "playerList",
            "league:",
            "manager:",
            "__NUXT__",
            "api.dongqiudi",
            "dongqiudi.com/api",
            "window.__NUXT__",
        };
        std::cout << "[DUMP] 搜索关键标记:\n";
        for (const auto& marker : markers) {
            size_t pos = html.find(marker);
            if (pos != std::string::npos) {
                std::cout << "  [找到] '" << marker << "' 在偏移 " << pos << "\n";
                size_t context_start = (pos > 50) ? pos - 50 : 0;
                size_t context_len = std::min(html.size() - context_start, size_t(200));
                std::string ctx = html.substr(context_start, context_len);
                for (auto& c : ctx) {
                    if (c < 32 && c != '\n' && c != '\r' && c != '\t') c = '.';
                }
                std::cout << "  [上下文] ..." << ctx << "...\n";
            } else {
                std::cout << "  [未找到] '" << marker << "'\n";
            }
        }
    }

    std::cout << "[DUMP] --- 尝试 JSON API ---\n";
    const char* api_urls[] = {
        "https://www.dongqiudi.com/api/team/",
        "https://api.dongqiudi.com/v1/team/",
        "https://api.dongqiudi.com/team/",
    };
    for (const auto& base : api_urls) {
        std::string api_url = base + team_id;
        std::cout << "[DUMP] 尝试: " << api_url << "\n";
        std::string json = WebClient::fetch(api_url);
        std::cout << "[DUMP]   响应大小: " << json.size() << " 字节\n";
        if (!json.empty()) {
            size_t show = std::min(json.size(), size_t(500));
            std::string snippet = json.substr(0, show);
            for (auto& c : snippet) { if (c < 32 && c != '\n' && c != '\r' && c != '\t') c = '.'; }
            std::cout << "[DUMP]   前" << show << "字符: " << snippet << "\n";
        }
    }

    } catch (const std::exception& e) {
        std::cerr << "[DUMP] 异常: " << e.what() << "\n";
    }
}

int main(int argc, char* argv[]) {
    SetConsoleOutputCP(CP_UTF8);

    // --test-dq <team> : Test dongqiudi client with a team name
    if (argc >= 3 && std::string(argv[1]) == "--test-dq") {
        testDongqiudi(argv[2]);
        return 0;
    }

    // --dump-html <team> : Dump raw HTML from dongqiudi for debugging
    if (argc >= 3 && std::string(argv[1]) == "--dump-html") {
        dumpDongqiudiHtml(argv[2]);
        return 0;
    }

    if (argc < 3) {
        printUsage(argv[0]);
        return 1;
    }

    std::string data_file = argv[1];
    std::string command = argv[2];

    CSVReader reader;
    if (!reader.load(data_file)) {
        std::cerr << "Error: cannot open " << data_file << std::endl;
        return 1;
    }

    auto& raw_data = reader.getData();
    if (raw_data.empty()) {
        std::cout << "No data found.\n";
        return 1;
    }

    Dataset dataset(raw_data);
    std::cout << "Loaded " << dataset.size() << " matches.\n";

    // Today's matches mode
    if (command == "--today") {
        std::string model = "elo";
        std::string demo_file = "";
        bool force_demo = false;
        for (int i = 3; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--model" && i+1 < argc) model = argv[++i];
            else if (arg == "--demo" && i+1 < argc) { demo_file = argv[++i]; force_demo = true; }
        }

        TodayPredictor predictor;
        predictor.trainModels(dataset);

        std::vector<TodayFixture> fixtures;

        if (force_demo) {
            if (!demo_file.empty()) {
                fixtures = predictor.loadDemoFixtures(demo_file);
            } else {
                fixtures = predictor.loadDemoFixtures("data/sample_fixtures.json");
            }
        } else {
            // 先尝试从 500.com 获取
            std::cout << "正在从 500.com 获取今日比赛数据...\n";
            fixtures = predictor.loadFromWubaicai();

            if (fixtures.empty()) {
                std::cout << "500.com 获取失败，尝试本地 JSON 配置...\n";
                fixtures = predictor.loadFromLocalJson("data/today_matches.json");
            }

            if (fixtures.empty()) {
                std::cout << "本地配置也不可用，尝试从竞彩网获取...\n";
                fixtures = predictor.loadFromJingcai();
            }

            if (fixtures.empty()) {
                std::cout << "竞彩网也获取失败，使用 Demo 数据...\n";
                fixtures = predictor.loadDemoFixtures("data/sample_fixtures.json");
            }
        }

        if (fixtures.empty()) {
            std::cout << "No fixtures available.\n";
            return 1;
        }

        if (model == "enhanced") {
            EnhancedPredictor enhanced;
            enhanced.train(dataset);
            std::cout << "\n========== 综合增强预测 (Enhanced) ==========\n";
            for (size_t i = 0; i < fixtures.size(); ++i) {
                const auto& fix = fixtures[i];
                std::cout << "\n--- 比赛 " << (i+1) << ": " << fix.home_team << " vs " << fix.away_team << " ---\n";
                auto pred = enhanced.predict(fix.home_team, fix.away_team);
                std::cout << enhanced.getFormReport(fix.home_team) << "\n";
                std::cout << enhanced.getFormReport(fix.away_team) << "\n";
                std::cout << enhanced.getHomeAwayReport(fix.home_team) << "\n";
                std::cout << enhanced.getHomeAwayReport(fix.away_team) << "\n";
                std::cout << "  状态加成: " << fix.home_team << " x" << std::fixed << std::setprecision(3)
                          << pred.form_factor_home << ", " << fix.away_team << " x" << pred.form_factor_away << "\n";
                std::cout << "  主客场加成: x" << pred.home_advantage_factor << "\n";
                std::cout << "  伤病影响: " << fix.home_team << " x" << pred.injury_factor_home
                          << ", " << fix.away_team << " x" << pred.injury_factor_away << "\n";
                std::cout << "  综合预测: " << fix.home_team << " " << (pred.home_win_prob*100) << "%, "
                          << "平 " << (pred.draw_prob*100) << "%, "
                          << fix.away_team << " " << (pred.away_win_prob*100) << "%\n";
                std::cout << "  ==> 预测结果: "
                          << (pred.predicted_result == Result::HomeWin ? fix.home_team + " 胜" :
                              pred.predicted_result == Result::Draw ? "平局" : fix.away_team + " 胜")
                          << "\n";
            }
        } else {
            predictor.predictAll(fixtures, model);
        }
        return 0;
    }

    // Statistics mode
    if (command != "--predict" && command != "--evaluate") {
        std::string team = command;
        StatsCalculator stats(dataset);
        auto ts = stats.computeTeamStats(team);
        if (ts.matches_played == 0) {
            std::cout << "Team \"" << team << "\" not found.\n";
        } else {
            std::cout << "\n=== Statistics for " << team << " ===\n";
            std::cout << "Matches played: " << ts.matches_played << "\n";
            std::cout << "Home win rate: " << std::fixed << std::setprecision(1) << (ts.home_win_rate * 100) << "%\n";
            std::cout << "Away win rate: " << (ts.away_win_rate * 100) << "%\n";
            std::cout << "Avg goals scored (home): " << ts.avg_goals_scored_home << "\n";
            std::cout << "Avg goals conceded (home): " << ts.avg_goals_conceded_home << "\n";
            std::cout << "Avg goals scored (away): " << ts.avg_goals_scored_away << "\n";
            std::cout << "Avg goals conceded (away): " << ts.avg_goals_conceded_away << "\n";
        }
        return 0;
    }

    // Predict mode
    if (command == "--predict") {
        if (argc < 5) { printUsage(argv[0]); return 1; }
        std::string home_team = argv[3];
        std::string away_team = argv[4];
        std::string model = "elo";
        double odds[3] = {0};
        bool have_odds = false;

        for (int i = 5; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--model" && i+1 < argc) model = argv[++i];
            else if (arg == "--odds" && i+3 < argc) {
                odds[0] = std::stod(argv[++i]);
                odds[1] = std::stod(argv[++i]);
                odds[2] = std::stod(argv[++i]);
                have_odds = true;
            }
        }

        if (model == "elo") {
            EloPredictor predictor;
            predictor.train(dataset);
            std::cout << "\nCurrent ratings:\n";
            std::cout << "  " << home_team << ": " << predictor.getRating(home_team) << "\n";
            std::cout << "  " << away_team << ": " << predictor.getRating(away_team) << "\n";
            auto pred = predictor.predict(home_team, away_team);
            std::cout << "\n=== Elo Prediction ===" << std::endl;
            std::cout << "  " << home_team << " win: " << (pred.home_win_prob * 100) << "%\n";
            std::cout << "  Draw: " << (pred.draw_prob * 100) << "%\n";
            std::cout << "  " << away_team << " win: " << (pred.away_win_prob * 100) << "%\n";
            std::cout << "  Predicted: " << (pred.predicted_result == Result::HomeWin ? "Home Win" :
                                             pred.predicted_result == Result::Draw ? "Draw" : "Away Win") << std::endl;
        } else if (model == "poisson") {
            PoissonPredictor predictor;
            predictor.train(dataset);
            auto pred = predictor.predict(home_team, away_team);
            std::cout << "\n=== Poisson Prediction ===" << std::endl;
            std::cout << "  " << home_team << " win: " << (pred.home_win_prob * 100) << "%\n";
            std::cout << "  Draw: " << (pred.draw_prob * 100) << "%\n";
            std::cout << "  " << away_team << " win: " << (pred.away_win_prob * 100) << "%\n";
            std::cout << "  Predicted: " << (pred.predicted_result == Result::HomeWin ? "Home Win" :
                                             pred.predicted_result == Result::Draw ? "Draw" : "Away Win") << std::endl;
        } else if (model == "logistic") {
            LogisticPredictor predictor;
            predictor.train(dataset);
            double h_odds, d_odds, a_odds;
            if (have_odds) {
                h_odds = odds[0]; d_odds = odds[1]; a_odds = odds[2];
            } else {
                // 默认赔率（实际应改进）
                h_odds = 2.5; d_odds = 3.3; a_odds = 2.8;
            }
            Eigen::VectorXd features(3);
            features << h_odds, d_odds, a_odds;
            auto pred = predictor.predictFeatures(features);
            std::cout << "\n=== Logistic Regression Prediction ===" << std::endl;
            std::cout << "  " << home_team << " win: " << (pred.home_win_prob * 100) << "%\n";
            std::cout << "  Draw: " << (pred.draw_prob * 100) << "%\n";
            std::cout << "  " << away_team << " win: " << (pred.away_win_prob * 100) << "%\n";
            std::cout << "  Predicted: " << (pred.predicted_result == Result::HomeWin ? "Home Win" :
                                             pred.predicted_result == Result::Draw ? "Draw" : "Away Win") << std::endl;
        } else if (model == "enhanced") {
            EnhancedPredictor predictor;
            predictor.train(dataset);
            auto pred = predictor.predict(home_team, away_team);
            std::cout << "\n=== 综合增强预测 (Enhanced) ===" << std::endl;
            std::cout << "  Elo 评分: " << home_team << "=" << (int)pred.elo_rating_home
                      << ", " << away_team << "=" << (int)pred.elo_rating_away << std::endl;
            std::cout << predictor.getFormReport(home_team) << std::endl;
            std::cout << predictor.getFormReport(away_team) << std::endl;
            std::cout << predictor.getHomeAwayReport(home_team) << std::endl;
            std::cout << predictor.getHomeAwayReport(away_team) << std::endl;
            std::cout << "  伤病影响: " << home_team << " x" << std::fixed << std::setprecision(3)
                      << pred.injury_factor_home << ", " << away_team << " x" << pred.injury_factor_away << std::endl;
            std::cout << "  状态加成: " << home_team << " x" << pred.form_factor_home
                      << ", " << away_team << " x" << pred.form_factor_away << std::endl;
            std::cout << "  主客场加成: x" << pred.home_advantage_factor << std::endl;
            std::cout << "  " << home_team << " 胜: " << (pred.home_win_prob * 100) << "%" << std::endl;
            std::cout << "  平局: " << (pred.draw_prob * 100) << "%" << std::endl;
            std::cout << "  " << away_team << " 胜: " << (pred.away_win_prob * 100) << "%" << std::endl;
            std::cout << "  预测结果: " << (pred.predicted_result == Result::HomeWin ? (home_team + " 胜") :
                                             pred.predicted_result == Result::Draw ? "平局" : away_team + " 胜") << std::endl;
        } else {
            std::cerr << "Unknown model: " << model << std::endl;
            return 1;
        }
        return 0;
    }

    // Evaluate mode
    if (command == "--evaluate") {
        std::string model = "elo";
        int k = 5;
        for (int i = 3; i < argc; ++i) {
            std::string arg = argv[i];
            if (arg == "--model" && i+1 < argc) model = argv[++i];
            else if (arg == "--cv" && i+1 < argc) k = std::stoi(argv[++i]);
        }
        EvaluationResult result;
        if (model == "elo") result = Evaluator::crossValidateElo(dataset, k);
        else if (model == "poisson") result = Evaluator::crossValidatePoisson(dataset, k);
        else if (model == "logistic") result = Evaluator::crossValidateLogistic(dataset, k);
        else { std::cerr << "Unknown model\n"; return 1; }

        std::cout << "\n=== Cross-Validation (" << model << ", k=" << k << ") ===\n";
        std::cout << "Overall accuracy: " << (result.accuracy * 100) << "%\n";
        std::cout << "Home win accuracy: " << (result.home_win_accuracy * 100) << "%\n";
        std::cout << "Draw accuracy: " << (result.draw_accuracy * 100) << "%\n";
        std::cout << "Away win accuracy: " << (result.away_win_accuracy * 100) << "%\n";
        std::cout << "Test matches: " << result.total << std::endl;
        return 0;
    }

    printUsage(argv[0]);
    return 1;
}
