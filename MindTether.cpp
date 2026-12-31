#define NOMINMAX
#define _WIN32_WINNT 0x0601
#define _WIN32_IE 0x0600
// MindTether.cpp : 定义应用程序的入口点。
//

#include "framework.h"
#include "MindTether.h"
#include <windows.h>
#include <commctrl.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audiopolicy.h>
#include <tlhelp32.h>
#include <string>
#include <iostream>
#include <ctime>
#include <fstream>
#include <sstream>
#include <vector>
#include <cstdlib>   // 提供 _wtof, _wtoi
//数据收集相关头文件
#include <iomanip>
// WebSocket HTTP 简易监听服务器（在独立线程中运行）
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#include <iphlpapi.h>          // 查询端口占用者（GetExtendedTcpTable）
#pragma comment(lib, "iphlpapi.lib")
#include <thread>
#include <map>
#include <algorithm>
#include <cmath>



#define MAX_LOADSTRING 100
//倒计时结束后四个按钮ID
#define ID_BTN_CONTINUE  1001
#define ID_BTN_REST      1002
#define ID_BTN_SETTINGS  1003
#define ID_BTN_EXIT      1004
// ==== 数据收集相关 ====
#define THINK_THRESHOLD_SEC   270   // 思考时间阈值，4.5分钟，超过这时间视为休息
//自定义编辑数据按钮
#define ID_BTN_VIEWDATA  1005
// 投入度分析按钮
#define ID_BTN_ANALYZE      1007
#define MIN_THINK_SEC 3   // 如果暂停持续时间 < 3秒，认为是操作中断，不记录Think
// 查看/编辑数据窗口里的日期范围控件
#define IDC_DTP_START        3001
#define IDC_DTP_END          3002
#define IDC_BTN_APPLY_DATE   3003


// 全局变量:
HINSTANCE hInst;                                // 当前实例
WCHAR szTitle[MAX_LOADSTRING];                  // 标题栏文本
WCHAR szWindowClass[MAX_LOADSTRING];            // 主窗口类名
IMMDeviceEnumerator* pEnumerator = nullptr;     //指针，类型为IMMDeviceEnumerator，作用是找到本地电脑上的音频设备，扬声器/耳机
IMMDevice* pDevice = nullptr;
IAudioSessionManager2* pSessionManager = nullptr;
IAudioSessionEnumerator* pSessionEnumerator = nullptr;
// 计时相关
int remindInterval = 20;     // 休息时间/提醒间隔（秒），测试时可先用 20 秒,原定600（10分钟）
bool reminded = false;         // 是否已触发提醒（避免反复弹框）
int updateCounter = 0;        // 计数器，用来控制检测间隔
bool lastPlayingState = false; // 缓存上一次的播放状态
int restSeconds = 0;   // 剩余休息秒数，0 表示不在休息中或已提醒
HWND hStatusText = nullptr;   // 用于显示状态的静态文本框句柄
HWND hBtnContinue = nullptr;
HWND hBtnRest = nullptr;
HWND hBtnSettings = nullptr;
HWND hBtnExit = nullptr;
double defaultRestMinutes = 10.0;   // 默认休息分钟数
int    ringCount = 6;              // 蜂鸣次数
//数据收集相关
bool isPausing = false;              // 是否正处于“暂停”状态
const int LEARN = 1;
const int THINK = 2;
const int REST = 3;
time_t pauseStartTimeStamp = 0;   // 记录暂停开始的时刻（time_t）
time_t learningStartTime = 0;   // 记录当前学习段开始的时刻（time_t）,用于计算本次学习持续多久
time_t quizStartTime = 0;      // 刷题开始时刻（time_t），0 表示不在刷题中
//自定义编辑数据按钮
HWND hBtnViewData = nullptr;
HWND hBtnQuiz = nullptr;   //刷题按钮
// 查看/编辑数据窗口
HWND hListView = nullptr;
// 刷题计时器字体（用于在对话框销毁时释放）
HFONT g_hQuizTimerFont = nullptr;
bool g_httpOk = false;         // HTTP 服务是否成功监听（失败则收不到扩展消息）
bool g_pauseRequested = false;  // 扩展请求暂停
bool g_playRequested = false;   // 扩展请求播放
time_t lastExtSignalTime = 0;   // 最近一次收到扩展信号的时间戳
bool g_extReportedPlaying = false;  // 扩展最近报告的播放状态（true=播放中, false=已暂停）
time_t candidatePauseStartTime = 0;   // 候选暂停开始时间戳（扩展防抖用）
int g_seekForwardCount = 0;          // 本学习段内向前快进次数（合并后的"真正"快进）
int g_seekBackwardCount = 0;         // 本学习段内向后回退次数（合并后的"真正"回退）
// 用户选择的展示日期范围，数据展示模块选择日期功能
std::string g_startDate = "";
std::string g_endDate = "";
int g_windowDays = 30;   // 分档基准窗口天数（默认30天），默认使用前30天的数据判定当天的投入度，不包含当天




// ---- 快进/回退合并统计 ----
const int SEEK_MERGE_WINDOW_SEC = 8;   // 合并时间窗口（秒）

struct SeekMergeState {
    bool windowActive = false;      // 窗口是否活跃
    time_t windowStartTime = 0;     // 窗口开始时间
    int forwardInWindow = 0;        // 窗口内 forward 次数
    int backwardInWindow = 0;       // 窗口内 backward 次数
};
SeekMergeState g_seekMerge;

// 前向声明（实现在 HandleHttpClient 之前）
void SettleSeekWindow();


// 此代码模块中包含的函数的前向声明:
ATOM                MyRegisterClass(HINSTANCE hInstance);
BOOL                InitInstance(HINSTANCE, int);
LRESULT CALLBACK    WndProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    About(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    SettingsProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    ViewDataProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    QuizProc(HWND, UINT, WPARAM, LPARAM);
void HttpServerThread();
std::string NormalizeDateStr(const std::string& date);   // 日期归一化（前向声明，供 WriteStudyLog 使用）
void HandleHttpClient(SOCKET client);


// 根据进程 ID 获取进程名，返回 ANSI 字符串（方便 cout 输出）
std::string GetProcessName(DWORD pid) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return "Unknown";

    PROCESSENTRY32W pe;
    pe.dwSize = sizeof(pe);

    if (Process32FirstW(snapshot, &pe)) {
        do {
            if (pe.th32ProcessID == pid) {
                // 将宽字符进程名转换成 std::string
                int len = WideCharToMultiByte(CP_UTF8, 0, pe.szExeFile, -1, NULL, 0, NULL, NULL);
                std::string name(len, 0);
                WideCharToMultiByte(CP_UTF8, 0, pe.szExeFile, -1, &name[0], len, NULL, NULL);
                // 去除末尾的 '\0'（string 构造已经自动处理了，但为了保险可以 pop_back）
                if (!name.empty() && name.back() == '\0') name.pop_back();
                CloseHandle(snapshot);
                return name;
            }
        } while (Process32NextW(snapshot, &pe));
    }
    CloseHandle(snapshot);
    return "Unknown";
}

// 检查 Edge 浏览器是否正在播放音频
bool IsEdgePlaying(IAudioSessionManager2* pSessionManager) {
    if (!pSessionManager) return false;

    IAudioSessionEnumerator* pEnumerator = nullptr;
    if (FAILED(pSessionManager->GetSessionEnumerator(&pEnumerator)))
        return false;

    bool playing = false;
    int count = 0;
    pEnumerator->GetCount(&count);
    for (int i = 0; i < count; ++i) {
        IAudioSessionControl* pControl = nullptr;
        if (FAILED(pEnumerator->GetSession(i, &pControl))) continue;

        // 1. 获取 IAudioSessionControl2 以得到进程 ID
        IAudioSessionControl2* pControl2 = nullptr;
        if (FAILED(pControl->QueryInterface(__uuidof(IAudioSessionControl2), (void**)&pControl2))) {
            pControl->Release();
            continue;
        }

        DWORD pid = 0;
        pControl2->GetProcessId(&pid);
        if (pid != 0) {
            std::string name = GetProcessName(pid);
            // 2. 仅对 Edge 的会话进行音量检测
            if (name == "msedge.exe") {
                // 通过音量峰值精确判断是否在播放
                IAudioMeterInformation* pMeter = nullptr;
                if (SUCCEEDED(pControl->QueryInterface(__uuidof(IAudioMeterInformation), (void**)&pMeter))) {
                    UINT channels = 0;
                    pMeter->GetMeteringChannelCount(&channels);
                    if (channels > 0) {
                        std::vector<float> peaks(channels);
                        if (SUCCEEDED(pMeter->GetChannelsPeakValues(channels, peaks.data()))) {
                            for (UINT j = 0; j < channels; ++j) {  // 注意变量名改为 j，避免和外层 i 冲突
                                if (peaks[j] > 0.001f) {
                                    playing = true;
                                    break;
                                }
                            }
                        }
                    }
                    pMeter->Release();
                }
            }
        }
        pControl2->Release();
        pControl->Release();
        if (playing) break; // 找到就提前结束
    }
    pEnumerator->Release();
    return playing;
}

//设置配置保存函数
void SaveSettings() {
    std::ofstream file("MindTether_settings.txt");
    if (file) {
        file << defaultRestMinutes << "\n" << ringCount;
    }
}

//加载配置函数
bool LoadSettings() {
    std::ifstream file("MindTether_settings.txt");
    if (file) {
        file >> defaultRestMinutes >> ringCount ;
        if (defaultRestMinutes <= 0) defaultRestMinutes = 10.0;
        if (ringCount <= 0) ringCount = 6;
        if (g_windowDays < 7 || g_windowDays > 180) g_windowDays = 30;
        remindInterval = static_cast<int>(defaultRestMinutes * 60);
        return true;
    }
    return false;
}

//蜂鸣器提醒休息时间结束
void Remind() {
    // 播放三次 2000Hz 的刺耳声，每次持续 400 毫秒，间隔 200 毫秒
    for (int i = 0; i <= ringCount; ++i) {
        Beep(2000, 400);   // 2000Hz，0.4秒
        Sleep(200);        // 间隔0.2秒
    }
}


// 获取当前时间，格式 HH:MM:SS
std::string GetNowTime() {
    time_t now = time(nullptr);
    tm tm_now;
    localtime_s(&tm_now, &now);
    std::ostringstream ss;
    ss << std::put_time(&tm_now, "%H:%M:%S");
    return ss.str();
}
// 获取当前日期，格式 YYYY-MM-DD
std::string GetTodayDate() {
    time_t now = time(nullptr);
    tm tm_now;
    localtime_s(&tm_now, &now);
    std::ostringstream ss;
    ss << std::put_time(&tm_now, "%Y-%m-%d");
    return ss.str();
}

// 清理 study_log.csv 末尾的空行和多余逗号，确保文件尾只有一个换行
void TrimTrailingEmptyLines() {
    // 1. 读取全部内容
    std::ifstream in("study_log.csv");
    if (!in.is_open()) return;
    std::stringstream ss;
    ss << in.rdbuf();
    in.close();
    std::string data = ss.str();

    // 2. 移除末尾的换行符、回车符、逗号
    while (!data.empty() && (data.back() == '\n' || data.back() == '\r' || data.back() == ',')) {
        data.pop_back();
    }

    // 3. 只补一个换行
    data += "\n";

    // 4. 用“截断”模式重新写入（关键：必须 trunc，否则旧内容会残留）
    std::ofstream out("study_log.csv", std::ios::out | std::ios::trunc);
    if (out.is_open()) {
        out << data;
        out.close();
    }
}


// 写一条学习数据到 study_log.csv
void WriteStudyLog(const std::string& typeText, int durationSec, int forwardSeek = 0, int backwardSeek = 0,
                   const std::string& quizScore = "", const std::string& quizSubject = "") {
    if (durationSec <= 0) return;


    TrimTrailingEmptyLines();

    // 计算当前时间（结束时刻）
    time_t end = time(nullptr);
    tm tm_end;
    localtime_s(&tm_end, &end);

    // 开始时间 = 结束时间 - 持续时间
    time_t start = end - durationSec;
    tm tm_start;
    localtime_s(&tm_start, &start);

    // 写入日期、时间
    char dateBuf[20], endTime[10], startTime[10];
    // 关键修复：日期使用开始时间（start）来生成，而不是结束时间（end）
    strftime(dateBuf, 20, "%Y-%m-%d", &tm_start);
    strftime(endTime, 10, "%H:%M:%S", &tm_end);
    strftime(startTime, 10, "%H:%M:%S", &tm_start);

    // 派生字段计算
    int dayOfWeek = tm_start.tm_wday;      // 0=周日, 1=周一... 6=周六
    // 转为 1=周一 ... 7=周日
    dayOfWeek = (dayOfWeek == 0) ? 7 : dayOfWeek;

    int hourOfDay = tm_start.tm_hour;      // 0-23

    // 计算当天 StudyStreak：读取已有CSV，统计同日同状态为Study的条数
    int studyStreak = 0;
    {
        std::ifstream read("study_log.csv");
        std::string line;
        bool firstLine = true;
        // 【修复】统一日期格式后再比较：CSV 中历史数据为 "2026/9/9"，
        //        而这里生成的 today 为 "2026-09-09"，直接字符串比较永远不相等，
        //        导致 StudyStreak 每次启动都从 1 重新计数。
        std::string today = NormalizeDateStr(dateBuf);
        while (std::getline(read, line)) {
            if (firstLine) { firstLine = false; continue; }
            if (line.empty()) continue;
            // 暴力解析：按逗号分割
            std::stringstream ss(line);
            std::string field;
            std::vector<std::string> fields;
            while (std::getline(ss, field, ',')) fields.push_back(field);
            // 格式：ID,Date,StartTime,EndTime,Status,DurationSec,SeekForwardCount,SeekBackwardCount,SourceType,...
            if (fields.size() >= 5 && NormalizeDateStr(fields[1]) == today
                && (fields[4] == "Study" || fields[4] == "Quiz")) {
                studyStreak++;
            }
        }
        read.close();
    }
    studyStreak++;  // 当前这条是新的Study，序号+1（如果不是Study，这个计数也不影响，但StudyStreak字段仅对Study有意义，其他状态我们可以置0或也递增？建议：只有Study记录才写实际序号，其他状态写0）

    // 当前状态是否为Study、Quiz决定StudyStreak是否填值
    int finalStreak = (typeText == "Study" || typeText == "Quiz") ? studyStreak : 0;

    // 写入文件（追加）
    std::ofstream file("study_log.csv", std::ios::app | std::ios::binary);
    if (!file) return;
    // 如果文件为空，写入表头
    file.seekp(0, std::ios::end);
    if (file.tellp() == 0) {
        file << "ID,Date,StartTime,EndTime,Status,DurationSec,SeekForwardCount,SeekBackwardCount,SourceType,DayOfWeek,HourOfDay,StudyStreak,QuizScore,QuizSubject,ManualNote\n";
    }

    // 获取ID（自增）：跳过空行/非法行，取最大 ID，避免空白行把 lastID 重置为 0
    int lastID = 0;
    {
        std::ifstream readLast("study_log.csv");
        std::string line;
        bool firstLine = true;
        while (std::getline(readLast, line)) {
            if (firstLine) { firstLine = false; continue; }
            if (line.empty()) continue;
            // 跳过不以数字开头的行（如空白/损坏行）
            if (line[0] < '0' || line[0] > '9') continue;
            int id = 0;
            if (sscanf_s(line.c_str(), "%d,", &id) == 1 && id > lastID) {
                lastID = id;   // 取最大 ID
            }
        }
        readLast.close();
    }
    int newID = lastID + 1;

    // 写入数据行（SourceType = Auto，手动字段留空）
    file << newID << "," << dateBuf << "," << startTime << "," << endTime << ","
        << typeText << "," << durationSec << ","
        << forwardSeek << "," << backwardSeek << ",Auto,"
        << dayOfWeek << "," << hourOfDay << "," << finalStreak
        << ",";
    if (!quizScore.empty()) {
        file << "\t" << quizScore;   // 前加 Tab，避免 Excel 把 "8/17" 识别成日期
    }
    file << "," << quizSubject << "," << "\n";   // QuizSubject 填值，ManualNote 留空

    // 写入完成后清零 seek 计数器，为下一段做准备
    g_seekForwardCount = 0;
    g_seekBackwardCount = 0;

    file.close();
}

// 结算已到期的合并窗口：判断窗口内 predominance，更新最终计数
void SettleSeekWindow() {
    if (!g_seekMerge.windowActive) return;

    int f = g_seekMerge.forwardInWindow;
    int b = g_seekMerge.backwardInWindow;
    int total = f + b;

    // 结算规则
    if (f > 0 && b == 0) {
        g_seekForwardCount++;
    }
    else if (b > 0 && f == 0) {
        g_seekBackwardCount++;
    }
    else if (f > 0 && b > 0) {
        if (f > b)       g_seekForwardCount++;
        else if (b > f)  g_seekBackwardCount++;
        // f == b: 放弃，不计数
    }

    std::cout << "[SEEK] 窗口结算  forward=" << f << "  backward=" << b
              << "  =>  累计 F=" << g_seekForwardCount << " B=" << g_seekBackwardCount << std::endl;

    // 重置窗口
    g_seekMerge.windowActive = false;
    g_seekMerge.windowStartTime = 0;
    g_seekMerge.forwardInWindow = 0;
    g_seekMerge.backwardInWindow = 0;
}

// 处理收到的 seek 事件，应用合并窗口逻辑
void HandleSeekMerge(const std::string& direction) {
    time_t now = time(nullptr);

    // 如果窗口活跃但已超时，先结算旧窗口
    if (g_seekMerge.windowActive) {
        double elapsed = difftime(now, g_seekMerge.windowStartTime);
        if (elapsed > SEEK_MERGE_WINDOW_SEC) {
            SettleSeekWindow();
        }
    }

    // 如果窗口不活跃（可能是新开启或刚结算），开启新窗口
    if (!g_seekMerge.windowActive) {
        g_seekMerge.windowActive = true;
        g_seekMerge.windowStartTime = now;
        g_seekMerge.forwardInWindow = 0;
        g_seekMerge.backwardInWindow = 0;

    }

    // 累加到当前窗口
    if (direction == "forward") {
        g_seekMerge.forwardInWindow++;
    }
    else if (direction == "backward") {
        g_seekMerge.backwardInWindow++;
    }

    std::cout << "[HTTP] 检测到 seek (" << direction
              << ")  窗口内 F=" << g_seekMerge.forwardInWindow
              << " B=" << g_seekMerge.backwardInWindow << std::endl;
}

void HandleHttpClient(SOCKET client) {
    // 【修复1】原实现只调用一次 recv：若 HTTP 头与 JSON body 分两次到达，
    //          会因读不到 type 字段而静默丢弃消息。现按 Content-Length 循环读取。
    // 【修复2】增加 2 秒接收超时，避免异常连接卡住线程。
    DWORD timeout = 2000;
    setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));

    std::string request;
    char buf[4096];
    size_t headerEnd = std::string::npos;
    size_t contentLength = 0;

    while (true) {
        int received = recv(client, buf, sizeof(buf) - 1, 0);
        if (received <= 0) break;
        request.append(buf, received);

        if (headerEnd == std::string::npos) {
            headerEnd = request.find("\r\n\r\n");
            if (headerEnd != std::string::npos) {
                std::string headers = request.substr(0, headerEnd);
                for (size_t k = 0; k < headers.size(); ++k)
                    headers[k] = (char)tolower((unsigned char)headers[k]);
                size_t pos = headers.find("content-length:");
                if (pos != std::string::npos)
                    contentLength = (size_t)strtoul(headers.c_str() + pos + 15, nullptr, 10);
            }
        }

        if (headerEnd != std::string::npos) {
            if (request.size() - (headerEnd + 4) >= contentLength) break;
        }
        else if (request.size() > 65536) {
            break;
        }
    }

    std::string body = (headerEnd != std::string::npos)
        ? request.substr(headerEnd + 4)
        : request;

    if (!body.empty()) {
        time_t nowT = time(nullptr);
        tm tt; localtime_s(&tt, &nowT);
        char ts[16];
        strftime(ts, sizeof(ts), "%H:%M:%S", &tt);

        bool isPlay = (body.find("play") != std::string::npos);
        bool isPause = (body.find("pause") != std::string::npos);

        if (isPlay && !isPause) {
            g_playRequested = true;
            g_pauseRequested = false;
            lastExtSignalTime = time(nullptr);
            g_extReportedPlaying = true;
            std::cout << "[" << ts << "][HTTP] 收到 play 信号（" << body.size() << " 字节）" << std::endl;
        }
        else if (isPause && !isPlay) {
            g_pauseRequested = true;
            g_playRequested = false;
            lastExtSignalTime = time(nullptr);
            g_extReportedPlaying = false;
            std::cout << "[" << ts << "][HTTP] 收到 pause 信号（" << body.size() << " 字节）" << std::endl;
        }
        else if (body.find("seek") != std::string::npos) {
            if (body.find("forward") != std::string::npos) HandleSeekMerge("forward");
            if (body.find("backward") != std::string::npos) HandleSeekMerge("backward");
        }
        else {
            std::cout << "[" << ts << "][HTTP] 未识别的消息：" << body.substr(0, 120) << std::endl;
        }
    }

    const char* resp = "HTTP/1.1 204 No Content\r\nContent-Length: 0\r\n\r\n";
    send(client, resp, (int)strlen(resp), 0);
    closesocket(client);
}


// 查询哪个进程正在监听指定端口（找不到时返回 false）
bool FindPortOwner(int port, std::string& procName, DWORD& pid) {
    procName = "";
    pid = 0;

    DWORD size = 0;
    if (GetExtendedTcpTable(nullptr, &size, FALSE, AF_INET,
                            TCP_TABLE_OWNER_PID_LISTENER, 0) != ERROR_INSUFFICIENT_BUFFER && size == 0) {
        return false;
    }
    std::vector<BYTE> buffer(size);
    if (GetExtendedTcpTable(buffer.data(), &size, FALSE, AF_INET,
                            TCP_TABLE_OWNER_PID_LISTENER, 0) != NO_ERROR) {
        return false;
    }

    PMIB_TCPTABLE_OWNER_PID table = (PMIB_TCPTABLE_OWNER_PID)buffer.data();
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        if (ntohs((u_short)table->table[i].dwLocalPort) == port) {
            pid = table->table[i].dwOwningPid;
            procName = GetProcessName(pid);
            return true;
        }
    }
    return false;
}

void HttpServerThread() {
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET server = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

    // 【注意】这里刻意不设置 SO_REUSEADDR：在 Windows 上它允许两个进程同时绑定
    //         同一端口，会使"端口被占用"的检查失效（两个进程都报告监听成功，
    //         但连接实际被先占者接管）。不加该选项时，端口冲突会明确返回错误。
    BOOL exclusive = TRUE;
    setsockopt(server, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&exclusive, sizeof(exclusive));

    sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(36789);   // 【修复】端口由 8080 改为 36789，避开被 Steam 占用的端口
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

    // 【修复】原实现未检查 bind/listen 返回值：端口被占用时会"假装监听成功"，
    //         导致软件永远收不到扩展消息，只能退回音频检测，把静音误判为暂停。
    if (bind(server, (sockaddr*)&addr, sizeof(addr)) == SOCKET_ERROR) {
        g_httpOk = false;
        int err = WSAGetLastError();

        // 自动查出占用该端口的程序，弹窗告知用户（不再让用户自己去命令行排查）
        std::string owner; DWORD ownerPid = 0;
        bool hasOwner = FindPortOwner(36789, owner, ownerPid);

        std::cout << "[HTTP] 错误：端口 36789 绑定失败，错误码 " << err << std::endl;
        if (hasOwner) {
            std::cout << "[HTTP] 占用该端口的程序：" << owner << "（PID " << ownerPid << "）" << std::endl;
        }

        if (hStatusText) {
            SetWindowTextW(hStatusText,
                hasOwner ? L"启动异常：通信端口被占用（详见弹窗提示）"
                         : L"启动异常：通信端口被占用");
        }
        wchar_t title[160];
        wcscpy_s(title, L"MindTether  ⚠ 通信端口被占用，浏览器扩展数据无法接收");

        wchar_t msg[1400];
        if (hasOwner) {
            swprintf_s(msg,
                L"MindTether 启动异常\n\n"
                L"本软件需要监听 127.0.0.1:36789 来接收浏览器扩展上报的播放状态，"
                L"但该端口已被其他程序占用。\n\n"
                L"占用端口的程序：%S\n进程 PID：%u\n\n"
                L"在解决之前，软件无法判断视频是否正在播放，"
                L"静音或无声时可能被误判为已暂停休息。\n\n"
                L"建议：关闭上述程序后重新启动 MindTether；"
                L"若无法关闭，请截图此提示联系开发者。",
                owner.c_str(), (unsigned)ownerPid);
        } else {
            swprintf_s(msg,
                L"MindTether 启动异常\n\n"
                L"本软件需要监听 127.0.0.1:36789 来接收浏览器扩展上报的播放状态，"
                L"但该端口无法绑定（错误码 %d）。\n\n"
                L"在解决之前，软件无法判断视频是否正在播放，"
                L"静音或无声时可能被误判为已暂停休息。\n\n"
                L"建议：以管理员身份运行，或联系开发者。", err);
        }

        if (hStatusText) {
            MessageBoxW(hStatusText, msg, title, MB_OK | MB_ICONWARNING);
        } else {
            MessageBoxW(nullptr, msg, title, MB_OK | MB_ICONWARNING);
        }
        closesocket(server);
        return;
    }
    if (listen(server, 10) == SOCKET_ERROR) {
        g_httpOk = false;
        std::cout << "[HTTP] 错误：监听失败，错误码 " << WSAGetLastError() << std::endl;
        closesocket(server);
        return;
    }

    g_httpOk = true;
    std::cout << "[HTTP] 监听成功：127.0.0.1:36789（等待浏览器扩展消息）" << std::endl;

    // 若之前因端口问题提示过异常，此处恢复正常显示
    if (hStatusText) {
        SetWindowTextW(hStatusText, L"当前状态：等待视频播放");
    }

    while (true) {
        SOCKET client = accept(server, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            std::cout << "[HTTP] accept 失败，错误码 " << WSAGetLastError() << std::endl;
            continue;
        }
        HandleHttpClient(client);
    }
    closesocket(server);
    WSACleanup();
}


// ==================== 启动时补录未记录的时间段 ====================
// 读取 study_log.csv 最后一条有效记录的 "EndTime"，计算到当前时间的间隔，
// 如果间隔大于某个阈值（例如 60 秒），则自动补写一条 Rest 记录到 CSV。

void AutoFillMissingTime() {
    // 1. 打开 CSV 并读取最后一行有效记录的日期和 EndTime
    std::string lastDate, lastEndTime;
    {
        std::ifstream file("study_log.csv");
        if (!file.is_open()) return;
        std::string line;
        bool firstLine = true;
        while (std::getline(file, line)) {
            if (firstLine) { firstLine = false; continue; }
            if (line.empty()) continue;
            // 去除可能的 \r 结尾
            if (!line.empty() && line.back() == '\r') line.pop_back();

            // 解析 CSV：需要第 2 列(Date)、第 4 列(EndTime)
            std::stringstream ss(line);
            std::string field;
            std::vector<std::string> fields;
            while (std::getline(ss, field, ',')) {
                // 去掉可能的前导 Tab
                if (!field.empty() && field[0] == '\t') field.erase(0, 1);
                fields.push_back(field);
            }
            if (fields.size() >= 5) {
                // 只取最后一个非空有效行
                if (!fields[1].empty() && !fields[3].empty()) {
                    lastDate = fields[1];
                    lastEndTime = fields[3];
                }
            }
        }
        file.close();
    }

    if (lastDate.empty() || lastEndTime.empty()) return;  // 没有任何记录则不处理

    // 2. 把 lastDate + " " + lastEndTime 解析为 time_t
    std::string lastDateTimeStr = lastDate + " " + lastEndTime;
    // 统一日期格式为 YYYY-MM-DD
    for (char& c : lastDate) if (c == '/') c = '-';
    lastDateTimeStr = lastDate + " " + lastEndTime;

    struct tm lastTm = {};
    // 使用 sscanf 安全解析
    int y = 0, m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    if (sscanf_s(lastDateTimeStr.c_str(), "%d-%d-%d %d:%d:%d",
        &y, &m, &d, &hh, &mm, &ss) != 6) return;

    lastTm.tm_year = y - 1900;
    lastTm.tm_mon = m - 1;
    lastTm.tm_mday = d;
    lastTm.tm_hour = hh;
    lastTm.tm_min = mm;
    lastTm.tm_sec = ss;
    lastTm.tm_isdst = -1;

    time_t lastTime = mktime(&lastTm);
    time_t now = time(nullptr);

    // 3. 判断间隔是否足够大（比如 > 60 秒才补录，否则没有意义）
    double gap = difftime(now, lastTime);
    if (gap < 60) return;  // 小于60秒不补录

    int gapSec = static_cast<int>(gap);

    // 4. 写入一条 Rest 记录（调用现有的 WriteStudyLog 函数）
    //    注意：WriteStudyLog 的参数是 typeText, durationSec, forwardSeek, backwardSeek
    WriteStudyLog("Rest", gapSec, 0, 0);

    std::cout << "[自动补录] 补写空白时间段 " << gapSec << " 秒" << std::endl;
}


int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
                     _In_opt_ HINSTANCE hPrevInstance,
                     _In_ LPWSTR    lpCmdLine,
                     _In_ int       nCmdShow)
{
    LoadSettings();

    AutoFillMissingTime();

    // 1. 初始化 COM 环境
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    // 2. 创建音频设备枚举器（这是通往扬声器的入口）
    
    InitCommonControls();
    std::thread(HttpServerThread).detach();

    HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        NULL,
        CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator),
        (void**)&pEnumerator
    );
    if (SUCCEEDED(hr)) {
        std::cout << "枚举器创建成功！" << std::endl;
    }
    else {
        std::cout << "创建失败，错误码: " << std::hex << hr << std::endl;
    }

    // 获取默认的声音渲染设备（扬声器/耳机）
    pEnumerator->GetDefaultAudioEndpoint(eRender, eConsole, &pDevice);
    /*
    eRender：表示要找的是“输出/播放”设备（扬声器），不是录音设备。
    eConsole：表示是给普通桌面程序用的设备角色。
    &pDevice：把拿到的设备对象指针写进 pDevice。
    */
    // 从设备激活会话管理器
    hr = pDevice->Activate(
        __uuidof(IAudioSessionManager2),
        CLSCTX_ALL,
        NULL,
        (void**)&pSessionManager
    );
    if (SUCCEEDED(hr)) {
        std::cout << "会话管理器获取成功！" << std::endl;
    }
    else {
        std::cout << "获取会话管理器失败，错误码: " << std::hex << hr << std::endl;
    }

    // 从管理器拿到会话枚举器
    hr = pSessionManager->GetSessionEnumerator(&pSessionEnumerator);
    if (FAILED(hr)) {
        std::cout << "获取会话枚举器失败, hr=" << std::hex << hr << std::endl;
        return -1;
    }

    // 如果启动时 Edge 正在播放，则记录学习开始时间
    if (IsEdgePlaying(pSessionManager)) {
        learningStartTime = time(nullptr);
    }

    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(lpCmdLine);

    // TODO: 在此处放置代码。

    // 初始化全局字符串
    LoadStringW(hInstance, IDS_APP_TITLE, szTitle, MAX_LOADSTRING);
    LoadStringW(hInstance, IDC_MINDTETHER, szWindowClass, MAX_LOADSTRING);
    MyRegisterClass(hInstance);

    // 执行应用程序初始化:
    if (!InitInstance (hInstance, nCmdShow))
    {
        return FALSE;
    }

    HACCEL hAccelTable = LoadAccelerators(hInstance, MAKEINTRESOURCE(IDC_MINDTETHER));

    MSG msg;

    // 主消息循环:
    while (GetMessage(&msg, nullptr, 0, 0))
    {
        if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg))
        {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }

    return (int) msg.wParam;
}



//
//  函数: MyRegisterClass()
//
//  目标: 注册窗口类。
//
ATOM MyRegisterClass(HINSTANCE hInstance)
{
    WNDCLASSEXW wcex;

    wcex.cbSize = sizeof(WNDCLASSEX);

    wcex.style          = CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc    = WndProc;
    wcex.cbClsExtra     = 0;
    wcex.cbWndExtra     = 0;
    wcex.hInstance      = hInstance;
    wcex.hIcon          = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_MINDTETHER));
    wcex.hCursor        = LoadCursor(nullptr, IDC_ARROW);
    wcex.hbrBackground  = (HBRUSH)(COLOR_WINDOW+1);
    wcex.lpszMenuName   = MAKEINTRESOURCEW(IDC_MINDTETHER);
    wcex.lpszClassName  = szWindowClass;
    wcex.hIconSm        = LoadIcon(wcex.hInstance, MAKEINTRESOURCE(IDI_SMALL));

    return RegisterClassExW(&wcex);
}

//   函数: InitInstance(HINSTANCE, int)
//
//   目标: 保存实例句柄并创建主窗口
//
//   注释:
//
//        在此函数中，我们在全局变量中保存实例句柄并
//        创建和显示主程序窗口。
BOOL InitInstance(HINSTANCE hInstance, int nCmdShow)
{
   hInst = hInstance; // 将实例句柄存储在全局变量中

   int winWidth = 800, winHeight = 600;
   HWND hWnd = CreateWindowW(szWindowClass, L"MindTether", WS_OVERLAPPEDWINDOW,
       CW_USEDEFAULT, 0, winWidth, winHeight, nullptr, nullptr, hInstance, nullptr);

   if (!hWnd)
   {
      return FALSE;
   }

   ShowWindow(hWnd, nCmdShow);
   // 首次检测播放状态并设置窗口标题
   bool playing = IsEdgePlaying(pSessionManager);
   SetWindowTextW(hWnd, L"MindTether");
   UpdateWindow(hWnd);

   return TRUE;
}

// 将 UTF-8 的 std::string 转换为宽字符串 std::wstring
std::wstring StringToWString(const std::string& str) {
    if (str.empty()) return L"";
    int len = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, NULL, 0);
    std::wstring wstr(len, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, &wstr[0], len);
    if (!wstr.empty() && wstr.back() == L'\0') {
        wstr.pop_back();
    }
    return wstr;
}

// 将宽字符串 std::wstring 转换为 UTF-8 的 std::string
std::string WStringToString(const std::wstring& wstr) {
    if (wstr.empty()) return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, NULL, 0, NULL, NULL);
    std::string str(len, 0);
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &str[0], len, NULL, NULL);
    if (!str.empty() && str.back() == '\0') str.pop_back();
    return str;
}


// ==================== 投入度分析模块 ====================

// 时段投入度得分结构体
struct PeriodScore {
    std::string date;   // 日期 YYYY-MM-DD
    int period;         // 0=上午, 1=下午, 2=晚上
    double score;       // 得分
    int level;          // 0=低, 1=中, 2=高
};

// 日期归一化：2026/8/11 或 2026-08-11 → 2026-08-11
std::string NormalizeDateStr(const std::string& date) {
    std::string s = date;
    for (char& c : s) if (c == '/') c = '-';
    std::stringstream ss(s);
    int y = 0, m = 0, d = 0;
    char c1 = 0, c2 = 0;
    if (!(ss >> y >> c1 >> m >> c2 >> d)) return date;
    std::ostringstream oss;
    oss << std::setw(4) << std::setfill('0') << y << '-'
        << std::setw(2) << std::setfill('0') << m << '-'
        << std::setw(2) << std::setfill('0') << d;
    return oss.str();
}

// "HH:MM:SS" → 秒
int TimeToSec(const std::string& t) {
    int h = 0, m = 0, s = 0;
    std::stringstream ss(t);
    char c;
    ss >> h >> c >> m >> c >> s;
    return h * 3600 + m * 60 + s;
}

// 记录内部表示
struct Rec {
    std::string date;
    int startSec;   // StartTime 相对当天 0 点的秒数
    int endSec;     // = startSec + durationSec（跨天时可能 > 86400）
    std::string status;   // Study / Think / Rest / Quiz
    int durationSec;
    int seekFwd;
    int seekBack;
};

time_t GetDayStart(time_t t) {
    tm tmTemp;
    localtime_s(&tmTemp, &t);
    tmTemp.tm_hour = 0;
    tmTemp.tm_min = 0;
    tmTemp.tm_sec = 0;
    tmTemp.tm_isdst = -1;
    return mktime(&tmTemp);
}

time_t MakeTimePoint(const std::string& date, int secOfDay) {
    int y = 0, m = 0, d = 0;
    sscanf_s(date.c_str(), "%d-%d-%d", &y, &m, &d);

    tm t = {};
    t.tm_year = y - 1900;
    t.tm_mon = m - 1;
    t.tm_mday = d;
    t.tm_hour = 0;
    t.tm_min = 0;
    t.tm_sec = 0;
    t.tm_isdst = -1;

    time_t dayStart = mktime(&t);
    return dayStart + secOfDay;
}

std::string FormatDate(time_t t) {
    tm tmTemp;
    localtime_s(&tmTemp, &t);
    char buf[16];
    strftime(buf, sizeof(buf), "%Y-%m-%d", &tmTemp);
    return std::string(buf);
}


// 主函数：计算每个日期三个时段的投入度得分和标签
std::vector<PeriodScore> ComputePeriodScores(const std::string& filename) {
    // ---- 读取并解析 CSV ----
    std::ifstream file(filename);
    if (!file.is_open()) return {};

    std::map<std::string, std::map<int, std::vector<Rec>>> grouped; // date -> period -> records
    std::string line;
    bool firstLine = true;
    while (std::getline(file, line)) {
        if (firstLine) { firstLine = false; continue; }
        if (line.empty()) continue;

        std::vector<std::string> f;
        std::stringstream ss(line);
        std::string field;
        while (std::getline(ss, field, ',')) f.push_back(field);
        if (f.size() < 8) continue;

        std::string date = NormalizeDateStr(f[1]);
        int startSec = TimeToSec(f[2]);
        std::string status = f[4];
        int durationSec = std::atoi(f[5].c_str());
        int seekFwd = std::atoi(f[6].c_str());
        int seekBack = std::atoi(f[7].c_str());

        if (durationSec <= 0) continue;

        // 原始记录的开始绝对时间
        time_t startAbs = MakeTimePoint(date, startSec);
        time_t endAbs = startAbs + durationSec;

        // 遍历这条记录覆盖到的每一天
        for (time_t dayStart = GetDayStart(startAbs); dayStart < endAbs; dayStart += 86400) {
            std::string dayStr = FormatDate(dayStart);

            // 三个时段窗口（相对当天 0 点的秒数）
            int periodStart[3] = { 9 * 3600, 12 * 3600, 19 * 3600 };
            int periodEnd[3] = { 12 * 3600, 19 * 3600, 24 * 3600 };

            for (int p = 0; p < 3; ++p) {
                time_t ps = dayStart + periodStart[p];
                time_t pe = dayStart + periodEnd[p];

                time_t overlapStart = (std::max)(startAbs, ps);
                time_t overlapEnd = (std::min)(endAbs, pe);
                int overlap = (int)(overlapEnd - overlapStart);

                if (overlap <= 0) continue;

                Rec r;
                r.date = dayStr;
                r.startSec = (int)(overlapStart - dayStart); // 相对当天 0 点
                r.durationSec = overlap;
                r.endSec = r.startSec + overlap;
                r.status = status;

                // seek 计数按重叠比例分配，避免跨时段重复计算
                if (durationSec > 0) {
                    r.seekFwd = (int)std::round(seekFwd * (double)overlap / durationSec);
                    r.seekBack = (int)std::round(seekBack * (double)overlap / durationSec);
                }
                else {
                    r.seekFwd = 0;
                    r.seekBack = 0;
                }

                grouped[dayStr][p].push_back(r);
            }
        }
    }
    file.close();

    // ---- 逐时段计算得分 ----
    std::vector<PeriodScore> scores;
    if (grouped.empty()) return scores;

    // 找出所有日期范围（grouped 的 key 已经是按字符串排序的）
    std::string minDate = grouped.begin()->first;
    std::string maxDate = grouped.rbegin()->first;

    // 用 time_t 枚举每一天
    time_t tCur = MakeTimePoint(minDate, 0);
    time_t tEnd = MakeTimePoint(maxDate, 0);

    for (time_t tDay = tCur; tDay <= tEnd; tDay += 86400) {
        std::string date = FormatDate(tDay);

        // 每一天固定处理三个时段（0=上午, 1=下午, 2=晚上）
        for (int period = 0; period < 3; ++period) {
            std::vector<Rec> recs;
            // 如果 grouped 里有对应数据，就拿出来；没有就保持空 vector
            auto itDate = grouped.find(date);
            if (itDate != grouped.end()) {
                auto itPeriod = itDate->second.find(period);
                if (itPeriod != itDate->second.end()) {
                    recs = itPeriod->second;
                }
            }

            std::sort(recs.begin(), recs.end(),
                [](const Rec& a, const Rec& b) { return a.startSec < b.startSec; });

            int periodStart, periodEnd;
            if (period == 0) { periodStart = 9 * 3600;  periodEnd = 12 * 3600; }
            else if (period == 1) { periodStart = 12 * 3600; periodEnd = 19 * 3600; }
            else { periodStart = 19 * 3600; periodEnd = 24 * 3600; }

            double score = 0.0;
            int cursor = periodStart;
            int focusSeconds = 0;

            for (const Rec& r : recs) {
                int s = r.startSec;
                int e = (std::min)(r.endSec, periodEnd);
                if (e <= s) continue;

                if (s > cursor) {
                    int gap = s - cursor;
                    score += gap * (-0.5);
                    focusSeconds = 0;
                }

                int dur = e - s;
                if (r.status == "Study") {
                    double adj = 1.0
                        + (std::min)(0.05 * r.seekBack, 0.2)
                        - (std::min)(0.05 * r.seekFwd, 0.2);
                    score += dur * 1.0 * adj;
                }
                else if (r.status == "Think") {
                    score += dur * 0.3;
                }
                else if (r.status == "Quiz") {
                    score += dur * 1.2;
                }
                else {
                    score += dur * (-0.5);
                }

                if (r.status == "Study" || r.status == "Quiz") {
                    int before = focusSeconds;
                    focusSeconds += dur;
                    if (before < 1800 && focusSeconds >= 1800) score += 5;
                    if (before < 3600 && focusSeconds >= 3600) score += 5;
                }
                else if (r.status == "Think") {
                    // Think 不清零也不累计
                }
                else {
                    focusSeconds = 0;
                }

                cursor = e;
            }

            // 时段末剩余空隙 → 视为 Rest
            if (cursor < periodEnd) {
                int gap = periodEnd - cursor;
                score += gap * (-0.5);
            }

            PeriodScore ps;
            ps.date = date;
            ps.period = period;
            ps.score = score;
            ps.level = 1;
            scores.push_back(ps);
        }
    }

    //// ---- 计算 μ、σ 并赋标签（固定基准期 + 滚动窗口）----
    //int n = (int)scores.size();
    //if (n == 0) return scores;

    //// 分档阈值系数
    //const double HIGH_K = 0.9;
    //const double LOW_K = 0.2;

    //// 收集所有不重复日期并排序
    //std::vector<std::string> allDates;
    //for (const auto& s : scores) {
    //    if (std::find(allDates.begin(), allDates.end(), s.date) == allDates.end())
    //        allDates.push_back(s.date);
    //}
    //std::sort(allDates.begin(), allDates.end());
    //int totalDays = (int)allDates.size();

    //// 预先为前 30 天算好一组 μ、σ（如果总天数不足 30，就用全部）
    //int baseEnd = (totalDays >= 30) ? 29 : (totalDays - 1);
    //double baseSum = 0.0;
    //int baseCount = 0;
    //for (const auto& s : scores) {
    //    int idx = (int)(std::find(allDates.begin(), allDates.end(), s.date) - allDates.begin());
    //    if (idx <= baseEnd) { baseSum += s.score; baseCount++; }
    //}
    //double baseMu = (baseCount > 0) ? baseSum / baseCount : 0.0;
    //double baseSumSq = 0.0;
    //for (const auto& s : scores) {
    //    int idx = (int)(std::find(allDates.begin(), allDates.end(), s.date) - allDates.begin());
    //    if (idx <= baseEnd) baseSumSq += (s.score - baseMu) * (s.score - baseMu);
    //}
    //double baseSigma = (baseCount > 0) ? std::sqrt(baseSumSq / baseCount) : 0.0;

    //// 逐条打分
    //for (auto& s : scores) {
    //    int idx = (int)(std::find(allDates.begin(), allDates.end(), s.date) - allDates.begin());

    //    double mu, sigma;
    //    if (idx < 30) {
    //        // 前 30 天：共用固定基准
    //        mu = baseMu;
    //        sigma = baseSigma;
    //    }
    //    else {
    //        // 第 31 天及以后：用前 30 天（不含自己）
    //        int winStart = idx - 30;
    //        int winEnd = idx - 1;

    //        double sum = 0.0;
    //        int count = 0;
    //        for (const auto& s2 : scores) {
    //            int idx2 = (int)(std::find(allDates.begin(), allDates.end(), s2.date) - allDates.begin());
    //            if (idx2 >= winStart && idx2 <= winEnd) { sum += s2.score; count++; }
    //        }
    //        if (count == 0) { s.level = 1; continue; }
    //        mu = sum / count;

    //        double sumSq = 0.0;
    //        for (const auto& s2 : scores) {
    //            int idx2 = (int)(std::find(allDates.begin(), allDates.end(), s2.date) - allDates.begin());
    //            if (idx2 >= winStart && idx2 <= winEnd)
    //                sumSq += (s2.score - mu) * (s2.score - mu);
    //        }
    //        sigma = std::sqrt(sumSq / count);
    //    }

    //    // 分档
    //    if (s.score > mu + HIGH_K * sigma)      s.level = 2;  // 高
    //    else if (s.score < mu - LOW_K * sigma)  s.level = 0;  // 低
    //    else                                    s.level = 1;  // 中
    //}

    return scores;
}

// 根据窗口天数，给所有得分动态判定高/中/低
void AssignLevels(std::vector<PeriodScore>& scores, int windowDays) {
    int n = (int)scores.size();
    if (n == 0) return;

    const double HIGH_K = 0.9;
    const double LOW_K = 0.2;

    // 收集所有不重复日期并排序
    std::vector<std::string> allDates;
    for (const auto& s : scores) {
        if (std::find(allDates.begin(), allDates.end(), s.date) == allDates.end())
            allDates.push_back(s.date);
    }
    std::sort(allDates.begin(), allDates.end());
    int totalDays = (int)allDates.size();

    // 预先为前 windowDays 天算好一组 μ、σ
    int baseEnd = (totalDays >= windowDays) ? (windowDays - 1) : (totalDays - 1);
    double baseSum = 0.0;
    int baseCount = 0;
    for (const auto& s : scores) {
        int idx = (int)(std::find(allDates.begin(), allDates.end(), s.date) - allDates.begin());
        if (idx <= baseEnd) { baseSum += s.score; baseCount++; }
    }
    double baseMu = (baseCount > 0) ? baseSum / baseCount : 0.0;
    double baseSumSq = 0.0;
    for (const auto& s : scores) {
        int idx = (int)(std::find(allDates.begin(), allDates.end(), s.date) - allDates.begin());
        if (idx <= baseEnd) baseSumSq += (s.score - baseMu) * (s.score - baseMu);
    }
    double baseSigma = (baseCount > 0) ? std::sqrt(baseSumSq / baseCount) : 0.0;

    // 逐条打分
    for (auto& s : scores) {
        int idx = (int)(std::find(allDates.begin(), allDates.end(), s.date) - allDates.begin());

        double mu, sigma;
        if (idx < windowDays) {
            // 前 windowDays 天：共用固定基准
            mu = baseMu;
            sigma = baseSigma;
        }
        else {
            // 第 windowDays+1 天及以后：用前 windowDays 天（不含自己）
            int winStart = idx - windowDays;
            int winEnd = idx - 1;

            double sum = 0.0;
            int count = 0;
            for (const auto& s2 : scores) {
                int idx2 = (int)(std::find(allDates.begin(), allDates.end(), s2.date) - allDates.begin());
                if (idx2 >= winStart && idx2 <= winEnd) { sum += s2.score; count++; }
            }
            if (count == 0) { s.level = 1; continue; }
            mu = sum / count;

            double sumSq = 0.0;
            for (const auto& s2 : scores) {
                int idx2 = (int)(std::find(allDates.begin(), allDates.end(), s2.date) - allDates.begin());
                if (idx2 >= winStart && idx2 <= winEnd)
                    sumSq += (s2.score - mu) * (s2.score - mu);
            }
            sigma = std::sqrt(sumSq / count);
        }

        // 分档
        if (s.score > mu + HIGH_K * sigma)      s.level = 2;  // 高
        else if (s.score < mu - LOW_K * sigma)  s.level = 0;  // 低
        else                                    s.level = 1;  // 中
    }
}

// 保存得分缓存到 Study_logScore.csv
void SaveScoreCache(const std::vector<PeriodScore>& scores) {
    std::ofstream file("Study_logScore.csv", std::ios::trunc);
    if (!file) return;
    file << "Date,Period,Score\n";
    for (const auto& s : scores) {
        file << s.date << "," << s.period << ","
            << std::fixed << std::setprecision(4) << s.score << "\n";
    }
}

// 从 Study_logScore.csv 读取得分缓存
bool LoadScoreCache(std::vector<PeriodScore>& scores) {
    scores.clear();
    std::ifstream file("Study_logScore.csv");
    if (!file.is_open()) return false;
    std::string line;
    bool firstLine = true;
    while (std::getline(file, line)) {
        if (firstLine) { firstLine = false; continue; }
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string dateStr, periodStr, scoreStr;
        std::getline(ss, dateStr, ',');
        std::getline(ss, periodStr, ',');
        std::getline(ss, scoreStr, ',');
        if (dateStr.empty() || periodStr.empty() || scoreStr.empty()) continue;
        PeriodScore ps;
        ps.date = dateStr;
        ps.period = std::atoi(periodStr.c_str());
        ps.score = std::atof(scoreStr.c_str());
        ps.level = 1;
        scores.push_back(ps);
    }
    return !scores.empty();
}

// 判断缓存文件是否比 study_log.csv 新
bool IsScoreCacheValid() {
    WIN32_FILE_ATTRIBUTE_DATA logAttr, cacheAttr;
    if (!GetFileAttributesExA("study_log.csv", GetFileExInfoStandard, &logAttr)) return false;
    if (!GetFileAttributesExA("Study_logScore.csv", GetFileExInfoStandard, &cacheAttr)) return false;
    return CompareFileTime(&cacheAttr.ftLastWriteTime, &logAttr.ftLastWriteTime) >= 0;
}

// 获取最近 N 天的日期字符串集合（YYYY-MM-DD）
std::vector<std::string> GetRecentDates(int days) {
    std::vector<std::string> dates;
    time_t now = time(nullptr);
    for (int i = 0; i < days; ++i) {
        time_t t = now - i * 86400;
        tm tmTemp;
        localtime_s(&tmTemp, &t);
        char buf[16];
        strftime(buf, sizeof(buf), "%Y-%m-%d", &tmTemp);
        dates.push_back(std::string(buf));
    }
    return dates;
}

// 投入度分析对话框过程函数（前向声明）
INT_PTR CALLBACK AnalyzeProc(HWND, UINT, WPARAM, LPARAM);




//  函数: WndProc(HWND, UINT, WPARAM, LPARAM)
//
//  目标: 处理主窗口的消息。
//
//  WM_COMMAND  - 处理应用程序菜单
//  WM_PAINT    - 绘制主窗口
//  WM_DESTROY  - 发送退出消息并返回
//
//主窗口函数
LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
    {
        SetTimer(hWnd, 1, 1000, nullptr);  // 定时器，每秒触发

        // 创建静态文本框，用于显示状态/倒计时
        hStatusText = CreateWindowW(L"STATIC", L"",
            WS_CHILD | WS_VISIBLE | SS_CENTER | SS_CENTERIMAGE,
            50, 50, 500, 150,   // x, y, 宽, 高
            hWnd, nullptr, hInst, nullptr);

        // 创建四个按钮
        int btnY = 220, btnH = 32, btnW = 110, btnGap = 12;
        int startX = 50;

        hBtnContinue = CreateWindowW(L"BUTTON", L"继续学习",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            startX, btnY, btnW, btnH,
            hWnd, (HMENU)ID_BTN_CONTINUE, hInst, nullptr);

        hBtnRest = CreateWindowW(L"BUTTON", L"再休息 5 分钟",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            startX + (btnW + btnGap), btnY, btnW, btnH,
            hWnd, (HMENU)ID_BTN_REST, hInst, nullptr);

        hBtnSettings = CreateWindowW(L"BUTTON", L"设  置",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            startX + 3  * (btnW + btnGap), btnY, btnW, btnH,
            hWnd, (HMENU)ID_BTN_SETTINGS, hInst, nullptr);

        hBtnExit = CreateWindowW(L"BUTTON", L"退  出",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            startX + 3 * (btnW + btnGap), btnY, btnW, btnH,
            hWnd, (HMENU)ID_BTN_EXIT, hInst, nullptr);

        //数据查看编辑
        hBtnViewData = CreateWindowW(L"BUTTON", L"查看/编辑数据",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            startX + 4 * (btnW + btnGap), btnY, btnW, btnH,
            hWnd, (HMENU)ID_BTN_VIEWDATA, hInst, nullptr);

        //刷题按钮
        hBtnQuiz = CreateWindowW(L"BUTTON", L"刷  题",
            WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            startX + 5 * (btnW + btnGap), btnY, btnW, btnH,
            hWnd, (HMENU)ID_BTN_QUIZ, hInst, nullptr);


        // 初始状态：隐藏“继续学习”和“再休息”，只留“设置”和“退出”
        ShowWindow(hBtnContinue, SW_HIDE);
        ShowWindow(hBtnRest, SW_HIDE);
        
        // 设置更醒目的字体（微软雅黑，32pt，加粗）
        HFONT hFont = CreateFontW(32, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_DONTCARE, L"Microsoft YaHei");
        if (hFont) {
            SendMessage(hStatusText, WM_SETFONT, (WPARAM)hFont, TRUE);
        }
    }
    break;
    case WM_SIZE:
    {
        if (hBtnExit != nullptr)
        {
            RECT rc;
            GetClientRect(hWnd, &rc);

            int btnW = 110;   // 和创建时保持一致
            int btnH = 32;    // 和创建时保持一致
            int margin = 20;  // 距离右边、底边的边距

            int x = rc.right - btnW - margin;
            int y = rc.bottom - btnH - margin;

            SetWindowPos(hBtnExit, nullptr, x, y, btnW, btnH,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        break;
    }
    case WM_TIMER:
        if (wParam == 1) {
            // 刷题进行中：暂停学习/休息状态机（不检测播放/暂停）
            if (quizStartTime != 0) break;

            bool playing = false;
            time_t now = time(nullptr);

            // ---- 检查 seek 合并窗口是否到期（HTTP 线程之外的兜底结算） ----
            if (g_seekMerge.windowActive) {
                double elapsed = difftime(now, g_seekMerge.windowStartTime);
                if (elapsed > SEEK_MERGE_WINDOW_SEC) {
                    SettleSeekWindow();
                }
            }

            // ---- 消费浏览器扩展信号（带防抖） ----
            if (g_playRequested) {
                g_extReportedPlaying = true;
                g_playRequested = false;
                candidatePauseStartTime = 0;  // 有播放信号，取消候选暂停
            }
            if (g_pauseRequested) {
                g_pauseRequested = false;
                g_extReportedPlaying = false;
                // 记录候选暂停开始时间（如果还没记录）
                if (candidatePauseStartTime == 0) {
                    candidatePauseStartTime = now;
                }
            }

            // ---- 判断播放状态来源 ----
            bool extSignalFresh = (lastExtSignalTime > 0 && now - lastExtSignalTime <= 10);
            if (extSignalFresh) {
                playing = g_extReportedPlaying;
                lastPlayingState = playing;
            }
            else {
                if (updateCounter % 4 == 0) {
                    playing = IsEdgePlaying(pSessionManager);
                    lastPlayingState = playing;
                }
                else {
                    playing = lastPlayingState;
                }
            }
            updateCounter++;

            // ---- 防抖：如果扩展报告暂停，但未持续3秒，视为仍在播放 ----
            bool effectivePlaying = playing;
            if (!playing && !isPausing && candidatePauseStartTime > 0) {
                int elapsed = (int)difftime(now, candidatePauseStartTime);
                if (elapsed < 3) {
                    effectivePlaying = true;   // 忽略这次暂停信号
                }
                else {
                    candidatePauseStartTime = 0;   // 确认暂停，清除候选
                }
            }

            if (effectivePlaying) {
                // 如果有候选暂停状态，取消它
                candidatePauseStartTime = 0;

                // ---- 状态切换：如果之前是暂停，现在恢复播放 ----
                if (isPausing) {
                    int pauseSec = (int)difftime(now, pauseStartTimeStamp);
                    if (pauseSec > 0) {
                        if (pauseSec <= MIN_THINK_SEC) {
                            // 忽略短暂中断，不写日志
                        }
                        else if (pauseSec <= THINK_THRESHOLD_SEC) {
                            WriteStudyLog("Think", pauseSec, g_seekForwardCount, g_seekBackwardCount);
                        }
                        else {
                            WriteStudyLog("Rest", pauseSec, g_seekForwardCount, g_seekBackwardCount);
                        }
                    }
                    isPausing = false;
                    learningStartTime = now;
                }

                // ---- 首次播放时初始化学习计时 ----
                // 如果程序启动时 Edge 未在播放，learningStartTime 始终为 0，
                // 导致第一个 Study 段无法被记录（包括其中的 seek 计数）。
                if (learningStartTime == 0) {
                    learningStartTime = now;
                }

                // ---- 原有 UI 重置 ----
                restSeconds = 0;
                reminded = false;
                SetWindowTextW(hStatusText, L"当前状态：正在播放");
                ShowWindow(hBtnContinue, SW_HIDE);
                ShowWindow(hBtnRest, SW_HIDE);
            }
            else {
                // ---- 状态切换：如果之前是播放，现在暂停 ----
                if (!isPausing) {
                    // 记录刚结束的学习段
                    if (learningStartTime > 0) {
                        int studySec = (int)difftime(now, learningStartTime);
                        if (studySec > 0) {
                            if (g_seekMerge.windowActive) SettleSeekWindow();  // 先结算待定的 seek 合并窗口，让计数计入本 Study 段
                            WriteStudyLog("Study", studySec, g_seekForwardCount, g_seekBackwardCount);
                        }
                        learningStartTime = 0;
                    }
                    // 开始暂停计时
                    pauseStartTimeStamp = now;
                    isPausing = true;

                    // 开始休息倒计时
                    if (restSeconds == 0 && !reminded) {
                        restSeconds = remindInterval;
                    }
                }

                // ---- 倒计时与提醒逻辑 ----
                if (restSeconds > 0) {
                    restSeconds--;
                }

                if (restSeconds > 0) {
                    int mins = restSeconds / 60;
                    int secs = restSeconds % 60;
                    wchar_t buf[100];
                    swprintf_s(buf, 100, L"休息剩余时间：%02d:%02d", mins, secs);
                    SetWindowTextW(hStatusText, buf);
                }
                else if (restSeconds == 0 && !reminded) {
                    SetWindowTextW(hStatusText, L"该继续学习了！");
                }
                else if (restSeconds == 0 && reminded) {
                    // 休息倒计时归零后，持续显示已休息时长（每秒跳动）
                    int restedSec = (int)difftime(now, pauseStartTimeStamp);
                    if (restedSec < 0) restedSec = 0;
                    int mins = restedSec / 60;
                    int secs = restedSec % 60;
                    wchar_t buf[100];
                    swprintf_s(buf, 100, L"休息中 已休息 %02d:%02d", mins, secs);
                    SetWindowTextW(hStatusText, buf);
                }

                if (restSeconds == 0 && !reminded) {
                    time_t now2 = time(nullptr);
                    int preRemindSec = (int)difftime(now2, pauseStartTimeStamp);
                    if (preRemindSec > 0) {
                        if (preRemindSec <= THINK_THRESHOLD_SEC)
                            WriteStudyLog("Think", preRemindSec, g_seekForwardCount, g_seekBackwardCount);
                        else
                            WriteStudyLog("Rest", preRemindSec, g_seekForwardCount, g_seekBackwardCount);
                    }
                    pauseStartTimeStamp = now2;

                    Remind();
                    SetWindowTextW(hStatusText, L"该回去学习了！");
                    ShowWindow(hBtnContinue, SW_SHOW);
                    ShowWindow(hBtnRest, SW_SHOW);
                    reminded = true;
                }
            }
        }
        break;
    case WM_COMMAND:
    {
        int wmId = LOWORD(wParam);
        // 处理按钮点击
        switch (wmId)
        {
        case ID_BTN_CONTINUE:
            // 继续学习：重置休息计时，进入监控状态
            restSeconds = 0;
            reminded = false;
            SetWindowTextW(hStatusText, L"当前状态：正在播放");
            ShowWindow(hBtnContinue, SW_HIDE);
            ShowWindow(hBtnRest, SW_HIDE);
            break;

        case ID_BTN_REST:
            // 再休息 5 分钟 = 300 秒
            restSeconds = 300;
            reminded = false;
            // 立即刷新显示
            {
                int mins = restSeconds / 60;
                int secs = restSeconds % 60;
                wchar_t buf[100];
                swprintf_s(buf, 100, L"休息剩余时间：%02d:%02d", mins, secs);
                SetWindowTextW(hStatusText, buf);
            }
            ShowWindow(hBtnContinue, SW_HIDE);
            ShowWindow(hBtnRest, SW_HIDE);
            break;

        case ID_BTN_SETTINGS:
            if (DialogBox(hInst, MAKEINTRESOURCE(IDD_SETTINGS_DIALOG), hWnd, SettingsProc) == IDOK) {
                // 如果当前正在休息，用新的休息时长重新开始倒计时
                if (restSeconds > 0) {
                    restSeconds = remindInterval;
                    int mins = restSeconds / 60;
                    int secs = restSeconds % 60;
                    wchar_t buf[100];
                    swprintf_s(buf, 100, L"休息剩余时间：%02d:%02d", mins, secs);
                    SetWindowTextW(hStatusText, buf);
                }
            }
            break;

        case ID_BTN_EXIT:
            DestroyWindow(hWnd);
            break;

        
        case ID_BTN_VIEWDATA:
            DialogBox(hInst, MAKEINTRESOURCE(IDD_VIEWDATA_DIALOG), hWnd, ViewDataProc);
            break;

        case ID_BTN_QUIZ:
        {
            time_t now = time(nullptr);
            // 1. 先结束当前正在进行的学习/休息段
            if (isPausing) {
                int pauseSec = (int)difftime(now, pauseStartTimeStamp);
                if (pauseSec > 0) {
                    if (pauseSec <= THINK_THRESHOLD_SEC)
                        WriteStudyLog("Think", pauseSec, g_seekForwardCount, g_seekBackwardCount);
                    else
                        WriteStudyLog("Rest", pauseSec, g_seekForwardCount, g_seekBackwardCount);
                }
                isPausing = false;
                pauseStartTimeStamp = 0;
            }
            else if (learningStartTime > 0) {
                int studySec = (int)difftime(now, learningStartTime);
                if (studySec > 0) {
                    if (g_seekMerge.windowActive) SettleSeekWindow();  // 先结算待定的 seek 合并窗口，让计数计入本 Study 段
                    WriteStudyLog("Study", studySec, g_seekForwardCount, g_seekBackwardCount);
                }
                learningStartTime = 0;
            }
            // 2. 开始刷题计时
            quizStartTime = now;
            // 3. 打开刷题弹窗
            DialogBox(hInst, MAKEINTRESOURCE(IDD_QUIZ_DIALOG), hWnd, QuizProc);
            break;
        }

            // 原有的菜单处理
        case IDM_ABOUT:
            DialogBox(hInst, MAKEINTRESOURCE(IDD_ABOUTBOX), hWnd, About);
            break;
        case IDM_EXIT:
            DestroyWindow(hWnd);
            break;
        default:
            return DefWindowProc(hWnd, message, wParam, lParam);
        }
    }
    break;
    case WM_PAINT:
        {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hWnd, &ps);
            // TODO: 在此处添加使用 hdc 的任何绘图代码...
            EndPaint(hWnd, &ps);
        }
        break;
    case WM_DESTROY: {
        KillTimer(hWnd, 1);

        // ======== 新增：关闭程序时，把当前未结束的状态补写入日志 ========
        time_t now = time(nullptr);

        if (isPausing) {
            // 当前处于暂停/休息状态：记录从暂停开始到现在的持续时长
            int pauseSec = (int)difftime(now, pauseStartTimeStamp);
            if (pauseSec > 0) {
                if (pauseSec <= THINK_THRESHOLD_SEC) {
                    WriteStudyLog("Think", pauseSec, g_seekForwardCount, g_seekBackwardCount);
                }
                else {
                    WriteStudyLog("Rest", pauseSec, g_seekForwardCount, g_seekBackwardCount);
                }
            }
        }
        else if (learningStartTime > 0) {
            // 当前处于学习状态：记录从学习开始到现在的持续时长
            int studySec = (int)difftime(now, learningStartTime);
            if (studySec > 0) {
                if (g_seekMerge.windowActive) SettleSeekWindow();  // 先结算待定的 seek 合并窗口，让计数计入本 Study 段
                WriteStudyLog("Study", studySec, g_seekForwardCount, g_seekBackwardCount);
            }
        }
        // ======== 新增结束 ========

        // 原来的资源释放代码保持不变
        if (pSessionEnumerator) { pSessionEnumerator->Release(); pSessionEnumerator = nullptr; }
        if (pSessionManager) { pSessionManager->Release(); pSessionManager = nullptr; }
        if (pDevice) { pDevice->Release(); pDevice = nullptr; }
        if (pEnumerator) { pEnumerator->Release(); pEnumerator = nullptr; }
        CoUninitialize();
        PostQuitMessage(0);
        break;
    }
    default:
        return DefWindowProc(hWnd, message, wParam, lParam);
    }
    return 0;
}

// “关于”框的消息处理程序。
INT_PTR CALLBACK About(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
    UNREFERENCED_PARAMETER(lParam);
    switch (message)
    {
    case WM_INITDIALOG:
        return (INT_PTR)TRUE;

    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
        {
            EndDialog(hDlg, LOWORD(wParam));
            return (INT_PTR)TRUE;
        }
        break;
    }
    return (INT_PTR)FALSE;
}



// 设置对话框的消息处理程序
INT_PTR CALLBACK SettingsProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
    UNREFERENCED_PARAMETER(lParam);
    switch (message)
    {
    case WM_INITDIALOG:
    {
        wchar_t buf[32];
        swprintf_s(buf, 32, L"%.1f", defaultRestMinutes);
        SetDlgItemTextW(hDlg, IDC_EDIT_RESTTIME, buf);
        swprintf_s(buf, 32, L"%d", ringCount);
        SetDlgItemTextW(hDlg, IDC_EDIT_RINGCOUNT, buf);
    }
    return (INT_PTR)TRUE;

    case WM_COMMAND:
    {
        int wmId = LOWORD(wParam);
        if (wmId == IDOK) {
            wchar_t buf[32];
            GetDlgItemTextW(hDlg, IDC_EDIT_RESTTIME, buf, 32);
            double min = _wtof(buf);
            if (min <= 0) min = 10.0;

            GetDlgItemTextW(hDlg, IDC_EDIT_RINGCOUNT, buf, 32);
            int ring = _wtoi(buf);
            if (ring <= 0) ring = 6;

            defaultRestMinutes = min;
            remindInterval = static_cast<int>(min * 60);
            ringCount = ring;

            SaveSettings();
            EndDialog(hDlg, IDOK);
            return (INT_PTR)TRUE;
        }
        else if (wmId == IDCANCEL) {
            EndDialog(hDlg, IDCANCEL);
            return (INT_PTR)TRUE;
        }
    }
    break;
    }
    return (INT_PTR)FALSE;
}



// 从 study_log.csv 读入数据，格式：ID,Date,StartTime,EndTime,Status,Duration(sec)
// 此函数仅为演示，使用方法：在弹窗初始化时调用
// 将 Date 字段统一为 "YYYY-MM-DD" 格式（兼容 "2026/8/11" 和 "2026-08-11"）
std::string NormalizeDate(const std::string& date) {
    std::string s = date;
    for (char& c : s) {
        if (c == '/') c = '-';
    }
    int y = 0, m = 0, d = 0;
    if (sscanf_s(s.c_str(), "%d-%d-%d", &y, &m, &d) != 3) {
        return date;   // 无法解析时原样返回
    }
    std::ostringstream oss;
    oss << std::setw(4) << std::setfill('0') << y << '-'
        << std::setw(2) << std::setfill('0') << m << '-'
        << std::setw(2) << std::setfill('0') << d;
    return oss.str();
}

// 获取 study_log.csv 中最早的一条日期（用于限制日历范围）
std::string GetFirstDateFromCSV() {
    std::ifstream file("study_log.csv");
    if (!file.is_open()) return GetTodayDate(); // 读不到就用今天
    std::string line;
    bool firstLine = true;
    while (std::getline(file, line)) {
        if (firstLine) { firstLine = false; continue; } // 跳过表头
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string field;
        std::vector<std::string> fields;
        while (std::getline(ss, field, ',')) fields.push_back(field);
        if (fields.size() >= 2) {
            file.close();
            return NormalizeDate(fields[1]); // 返回第一条有效数据的日期
        }
    }
    file.close();
    return GetTodayDate();
}


// 修改函数签名，增加起始和结束日期参数
void LoadCSVToListView(HWND hList, const std::string& startDate, const std::string& endDate) {

    // 读取CSV
    std::ifstream file("study_log.csv");
    if (!file.is_open()) {
        MessageBoxW(nullptr, L"无法打开 study_log.csv", L"错误", MB_OK | MB_ICONERROR);
        return;
    }

    // 读取表头（第一行），按逗号拆分得到所有列名
    std::string headerLine;
    if (!std::getline(file, headerLine) || headerLine.empty()) {
        file.close();
        return;
    }
    std::vector<std::string> headers;
    {
        std::stringstream ss(headerLine);
        std::string h;
        while (std::getline(ss, h, ',')) {
            headers.push_back(h);
        }
    }
    int colCount = (int)headers.size();

    // 为每一列动态创建 ListView 列（统一列宽 80 像素）
    LVCOLUMNW col;
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
    for (int i = 0; i < colCount; ++i) {
        col.cx = 80;
        std::wstring wcol = StringToWString(headers[i]);
        col.pszText = (LPWSTR)wcol.c_str();
        ListView_InsertColumn(hList, i, &col);
    }

    // ========== 修改这里：不再计算今天和昨天，直接使用传入的日期范围 ==========
    // 如果传入的日期为空，则不做限制（显示全部数据）
    std::string realStartDate = startDate.empty() ? "1970-01-01" : startDate;
    std::string realEndDate = endDate.empty() ? "2099-12-31" : endDate;
    // ======================================================================

    std::string line;
    int row = 0;
    while (std::getline(file, line)) {
        if (line.empty()) continue;

        // 按逗号分割整行
        std::vector<std::string> fields;
        std::stringstream ss(line);
        std::string field;
        while (std::getline(ss, field, ',')) {
            fields.push_back(field);
        }
        if (fields.size() < 1) continue;

        // 去掉字段开头的 Tab（WriteStudyLog 为避免 Excel 日期识别而在 QuizScore 前加的）
        for (std::string& f : fields) {
            if (!f.empty() && f[0] == '\t') {
                f.erase(0, 1);
            }
        }

        // ========== 修改这里：按传入的日期范围过滤 ==========
        if (fields.size() >= 2) {
            std::string normDate = NormalizeDate(fields[1]);
            // 日期字符串格式为 "YYYY-MM-DD"，可以直接用字符串比较大小
            if (normDate < realStartDate || normDate > realEndDate) {
                continue;   // 不在范围内的数据不加载
            }
        }
        // ====================================================

        // 插入新行（第 0 列）
        LVITEMW item;
        item.mask = LVIF_TEXT;
        item.iItem = row;
        item.iSubItem = 0;
        std::wstring firstW = StringToWString(fields[0]);
        item.pszText = (LPWSTR)firstW.c_str();
        if (ListView_InsertItem(hList, &item) == -1) continue;

        // 功能二：填充所有字段到对应列
        for (int c = 1; c < colCount && c < (int)fields.size(); ++c) {
            std::wstring wstr = StringToWString(fields[c]);
            ListView_SetItemText(hList, row, c, (LPWSTR)wstr.c_str());
        }
        row++;
    }
    file.close();
}

// 查看/编辑数据窗口过程函数
INT_PTR CALLBACK ViewDataProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_INITDIALOG: {
        // 从资源中获取 ListView 句柄（ID 1001）
        hListView = GetDlgItem(hDlg, 1001);

        // 设置扩展样式：整行选中 + 网格线
        ListView_SetExtendedListViewStyle(hListView, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

        // 1. 初始化日期范围（如果全局变量为空，默认展示最近 7 天）
        if (g_startDate.empty() || g_endDate.empty()) {
            time_t now = time(nullptr);
            time_t start = now - 7 * 86400;
            struct tm tmStart, tmEnd;
            localtime_s(&tmStart, &start);
            localtime_s(&tmEnd, &now);
            char startBuf[16], endBuf[16];
            strftime(startBuf, sizeof(startBuf), "%Y-%m-%d", &tmStart);
            strftime(endBuf, sizeof(endBuf), "%Y-%m-%d", &tmEnd);
            g_startDate = startBuf;
            g_endDate = endBuf;
        }

        // 加载 CSV 数据
        LoadCSVToListView(hListView, g_startDate, g_endDate);

        // 3. 动态创建日期范围控件（移到下一行，避免拥挤）
        HWND hBtnAnalyze = GetDlgItem(hDlg, ID_BTN_ANALYZE);
        RECT rcAnalyze;
        GetWindowRect(hBtnAnalyze, &rcAnalyze);
        MapWindowPoints(NULL, hDlg, (LPPOINT)&rcAnalyze, 2);

        // 计算位置：X 坐标与投入度按钮左对齐，Y 坐标移到按钮下方 15 像素处
        int ctrlY = rcAnalyze.bottom + 15;
        int ctrlH = 24;                     // 控件高度
        int startX = rcAnalyze.left;        // 与“投入度分析”按钮左对齐

        // “从”标签
        CreateWindowW(L"STATIC", L"从:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
            startX, ctrlY, 22, ctrlH, hDlg, nullptr, hInst, nullptr);

        // 起始日期 DateTimePicker
        HWND hDtpStart = CreateWindowExW(0, DATETIMEPICK_CLASSW, L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | DTS_SHORTDATEFORMAT,
            startX + 26, ctrlY, 100, ctrlH, hDlg, (HMENU)IDC_DTP_START, hInst, nullptr);
        DateTime_SetFormat(hDtpStart, L"yyyy-MM-dd");

        // “到”标签
        CreateWindowW(L"STATIC", L"到:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
            startX + 135, ctrlY, 22, ctrlH, hDlg, nullptr, hInst, nullptr);

        // 结束日期 DateTimePicker
        HWND hDtpEnd = CreateWindowExW(0, DATETIMEPICK_CLASSW, L"",
            WS_CHILD | WS_VISIBLE | WS_BORDER | DTS_SHORTDATEFORMAT,
            startX + 161, ctrlY, 100, ctrlH, hDlg, (HMENU)IDC_DTP_END, hInst, nullptr);
        DateTime_SetFormat(hDtpEnd, L"yyyy-MM-dd");

        // “应用”按钮
        CreateWindowW(L"BUTTON", L"应用", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
            startX + 271, ctrlY, 50, ctrlH, hDlg, (HMENU)IDC_BTN_APPLY_DATE, hInst, nullptr);

        // 4. 设置 DateTimePicker 的初始值
        int y, m, d;
        SYSTEMTIME stStart = { 0 }, stEnd = { 0 };
        sscanf_s(g_startDate.c_str(), "%d-%d-%d", &y, &m, &d);
        stStart.wYear = y; stStart.wMonth = m; stStart.wDay = d;
        sscanf_s(g_endDate.c_str(), "%d-%d-%d", &y, &m, &d);
        stEnd.wYear = y; stEnd.wMonth = m; stEnd.wDay = d;

        DateTime_SetSystemtime(hDtpStart, GDT_VALID, &stStart);
        DateTime_SetSystemtime(hDtpEnd, GDT_VALID, &stEnd);

        // 设置字体
        HFONT hFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        SendMessageW(hListView, WM_SETFONT, (WPARAM)hFont, TRUE);

        // 手动触发初始布局
        SendMessageW(hDlg, WM_SIZE, 0, 0);

        return (INT_PTR)TRUE;
    }
    case WM_COMMAND: {
        int wmId = LOWORD(wParam);

        // 处理编辑/保存按钮
        if (wmId == ID_BTN_EDITMODE) {
            // 这里只是测试，后续会实现编辑模式切换
            MessageBoxW(hDlg, L"编辑模式功能将在下一步实现。", L"提示", MB_OK | MB_ICONINFORMATION);
            return (INT_PTR)TRUE;
        }
        // 处理重置按钮
        else if (wmId == ID_BTN_RESET) {
            MessageBoxW(hDlg, L"重置功能将在下一步实现。", L"提示", MB_OK | MB_ICONINFORMATION);
            return (INT_PTR)TRUE;
        }
        // 处理新增数据条按钮
        else if (wmId == ID_BTN_ADDNEW) {
            MessageBoxW(hDlg, L"新增数据条功能将在下一步实现。", L"提示", MB_OK | MB_ICONINFORMATION);
            return (INT_PTR)TRUE;
        }
        // 处理“应用”日期按钮
        else if (wmId == IDC_BTN_APPLY_DATE) {
            HWND hDtpStart = GetDlgItem(hDlg, IDC_DTP_START);
            HWND hDtpEnd = GetDlgItem(hDlg, IDC_DTP_END);
            SYSTEMTIME stStart, stEnd;
            DateTime_GetSystemtime(hDtpStart, &stStart);
            DateTime_GetSystemtime(hDtpEnd, &stEnd);

            char startBuf[16], endBuf[16];
            sprintf_s(startBuf, "%04d-%02d-%02d", stStart.wYear, stStart.wMonth, stStart.wDay);
            sprintf_s(endBuf, "%04d-%02d-%02d", stEnd.wYear, stEnd.wMonth, stEnd.wDay);

            if (std::string(startBuf) > std::string(endBuf)) {
                MessageBoxW(hDlg, L"起始日期不能晚于结束日期", L"提示", MB_OK | MB_ICONWARNING);
                return (INT_PTR)TRUE;
            }

            g_startDate = startBuf;
            g_endDate = endBuf;

            // 清空列表并重新加载
            ListView_DeleteAllItems(hListView);
            LoadCSVToListView(hListView, g_startDate, g_endDate);
            return (INT_PTR)TRUE;
        }
        // 打开投入度分析对话框
        else if (wmId == ID_BTN_ANALYZE) {
            DialogBox(hInst, MAKEINTRESOURCE(IDD_ANALYZE_DIALOG), hDlg, AnalyzeProc);
            return (INT_PTR)TRUE;
        }

        // 关闭按钮 / 右上角 X
        if (wmId == IDOK || wmId == IDCANCEL) {
            EndDialog(hDlg, wmId);
            return (INT_PTR)TRUE;
        }
        break;
    }
    }
    return (INT_PTR)FALSE;
}

// 进入休息倒计时状态（刷题结束后调用）
void EnterRestCountdown() {
    isPausing = true;
    pauseStartTimeStamp = time(nullptr);
    restSeconds = remindInterval;
    reminded = false;
    int mins = restSeconds / 60;
    int secs = restSeconds % 60;
    wchar_t buf[100];
    swprintf_s(buf, 100, L"休息剩余时间：%02d:%02d", mins, secs);
    SetWindowTextW(hStatusText, buf);
    ShowWindow(hBtnContinue, SW_HIDE);
    ShowWindow(hBtnRest, SW_HIDE);
}


// 刷题对话框的消息处理程序
INT_PTR CALLBACK QuizProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
    UNREFERENCED_PARAMETER(lParam);
    switch (message)
    {
    case WM_INITDIALOG:
    {
        // 1. 创建大号粗体字体用于计时显示
        g_hQuizTimerFont = CreateFontW(28, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_DONTCARE, L"Microsoft YaHei");
        if (g_hQuizTimerFont) {
            SendDlgItemMessageW(hDlg, IDC_QUIZ_TIMER, WM_SETFONT,
                (WPARAM)g_hQuizTimerFont, TRUE);
        }

        // 2. 立即刷新一次，避免显示空白
        {
            time_t now = time(nullptr);
            int sec = (int)difftime(now, quizStartTime);
            if (sec < 0) sec = 0;
            wchar_t buf[32];
            swprintf_s(buf, 32, L"%02d:%02d", sec / 60, sec % 60);
            SetDlgItemTextW(hDlg, IDC_QUIZ_TIMER, buf);
        }

        // 3. 启动定时器，每秒触发一次
        SetTimer(hDlg, 1, 1000, nullptr);
        return (INT_PTR)TRUE;
    }

    case WM_TIMER:
    {
        if (wParam == 1) {
            time_t now = time(nullptr);
            int sec = (int)difftime(now, quizStartTime);
            if (sec < 0) sec = 0;
            wchar_t buf[32];
            swprintf_s(buf, 32, L"%02d:%02d", sec / 60, sec % 60);
            SetDlgItemTextW(hDlg, IDC_QUIZ_TIMER, buf);
        }
        return (INT_PTR)TRUE;
    }

    case WM_DESTROY:
    {
        KillTimer(hDlg, 1);
        if (g_hQuizTimerFont) {
            DeleteObject(g_hQuizTimerFont);
            g_hQuizTimerFont = nullptr;
        }
        return (INT_PTR)TRUE;
    }

    case WM_COMMAND:
    {
        int wmId = LOWORD(wParam);
        if (wmId == IDOK) {
            // 读取科目和得分（允许留空）
            wchar_t subjBuf[128] = { 0 };
            wchar_t scoreBuf[64] = { 0 };
            GetDlgItemTextW(hDlg, IDC_EDIT_QUIZ_SUBJECT, subjBuf, 128);
            GetDlgItemTextW(hDlg, IDC_EDIT_QUIZ_SCORE, scoreBuf, 64);

            // 转成 UTF-8 字符串以便写入 CSV
            std::string subject = WStringToString(subjBuf);
            std::string score = WStringToString(scoreBuf);

            // 停止计时：刷题时长 = 从点"刷题"到点"确定"的秒数
            time_t now = time(nullptr);
            int quizDur = (int)difftime(now, quizStartTime);
            if (quizDur < 0) quizDur = 0;
            if (quizDur <= 0) quizDur = 1;   // 兜底：至少记 1 秒

            // 写入 Quiz 记录
            WriteStudyLog("Quiz", quizDur, 0, 0, score, subject);

            // 结束刷题，恢复休息倒计时状态
            quizStartTime = 0;
            isPausing = false;
            learningStartTime = 0;
            restSeconds = 0;
            reminded = false;
            SetWindowTextW(hStatusText, L"刷题结束，等待状态检测");
            ShowWindow(hBtnContinue, SW_HIDE);
            ShowWindow(hBtnRest, SW_HIDE);

            EndDialog(hDlg, IDOK);
            return (INT_PTR)TRUE;
        }
        else if (wmId == IDCANCEL) {
            // 取消：不写 Quiz 记录，同样恢复状态
            time_t now = time(nullptr);
            int quizCancelSec = (int)difftime(now, quizStartTime);
            if (quizCancelSec <= 0) quizCancelSec = 0;
            if (quizCancelSec > 0) {
                if (quizCancelSec <= THINK_THRESHOLD_SEC)
                    WriteStudyLog("Think", quizCancelSec, g_seekForwardCount, g_seekBackwardCount);
                else
                    WriteStudyLog("Rest", quizCancelSec, g_seekForwardCount, g_seekBackwardCount);
            }
            quizStartTime = 0;
            isPausing = false;
            learningStartTime = 0;
            restSeconds = 0;
            reminded = false;
            SetWindowTextW(hStatusText, L"刷题结束，等待状态检测");
            ShowWindow(hBtnContinue, SW_HIDE);
            ShowWindow(hBtnRest, SW_HIDE);
            EndDialog(hDlg, IDCANCEL);
            return (INT_PTR)TRUE;
        }
    }
    break;
    }
    return (INT_PTR)FALSE;
}

// ===== 分析数据缓存 =====
static std::vector<PeriodScore> g_allScores;         // 所有日期的得分（不含 level）
static std::vector<PeriodScore> g_filteredScores;    // 过滤并判档后的结果
static bool g_allScoresLoaded = false;
static std::string g_cachedStart;
static std::string g_cachedEnd;
static int g_cachedWindowDays = -1;
static FILETIME g_cachedLogTime = { 0, 0 };

void RefreshAnalyzeScores() {
    // 1. 检查 study_log.csv 是否比上次加载更新
    WIN32_FILE_ATTRIBUTE_DATA logAttr;
    bool logChanged = false;
    if (GetFileAttributesExA("study_log.csv", GetFileExInfoStandard, &logAttr)) {
        if (CompareFileTime(&logAttr.ftLastWriteTime, &g_cachedLogTime) > 0) {
            logChanged = true;
            g_cachedLogTime = logAttr.ftLastWriteTime;
        }
    }

    // 2. 需要重新加载全部得分
    if (!g_allScoresLoaded || logChanged) {
        if (IsScoreCacheValid()) {
            if (!LoadScoreCache(g_allScores)) {
                g_allScores = ComputePeriodScores("study_log.csv");
                SaveScoreCache(g_allScores);
            }
        }
        else {
            g_allScores = ComputePeriodScores("study_log.csv");
            SaveScoreCache(g_allScores);
        }
        g_allScoresLoaded = true;
    }

    // 3. 判断是否需要重新判档 + 过滤
    bool needRefresh = false;
    if (g_cachedStart != g_startDate || g_cachedEnd != g_endDate) needRefresh = true;
    if (g_cachedWindowDays != g_windowDays) needRefresh = true;
    if (g_filteredScores.empty()) needRefresh = true;

    if (needRefresh) {
        std::vector<PeriodScore> scored = g_allScores;
        AssignLevels(scored, g_windowDays);

        g_filteredScores.clear();
        for (const auto& s : scored) {
            if (s.date >= g_startDate && s.date <= g_endDate) {
                g_filteredScores.push_back(s);
            }
        }

        g_cachedStart = g_startDate;
        g_cachedEnd = g_endDate;
        g_cachedWindowDays = g_windowDays;
    }
}

const std::vector<PeriodScore>& GetAnalyzeScores() {
    RefreshAnalyzeScores();
    return g_filteredScores;
}

// 投入度分析对话框过程函数
INT_PTR CALLBACK AnalyzeProc(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_INITDIALOG: {
        HWND hList = GetDlgItem(hDlg, IDC_ANALYZE_LIST);
        ListView_SetExtendedListViewStyle(hList, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES);

        // 设置表格列
        const wchar_t* headers[] = { L"日期", L"时段", L"得分", L"投入度" };
        LVCOLUMNW col;
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        for (int i = 0; i < 4; ++i) {
            col.cx = 130;
            col.pszText = (LPWSTR)headers[i];
            ListView_InsertColumn(hList, i, &col);
        }

        // 获取投入度数据（带缓存）
        const std::vector<PeriodScore>& filtered = GetAnalyzeScores();

        // 填充表格
        const char* periodNames[3] = { "上午", "下午", "晚上" };
        const char* levelNames[3] = { "低", "中", "高" };
        int row = 0;
        for (const auto& s : filtered) {
            std::string dateStr = s.date;
            std::string periodStr = periodNames[s.period];
            char scoreBuf[32];
            snprintf(scoreBuf, sizeof(scoreBuf), "%.1f", s.score);
            std::string scoreStr(scoreBuf);
            std::string levelStr = levelNames[s.level];

            LVITEMW item;
            item.mask = LVIF_TEXT;
            item.iItem = row;
            item.iSubItem = 0;
            std::wstring wDate = StringToWString(dateStr);
            item.pszText = (LPWSTR)wDate.c_str();
            ListView_InsertItem(hList, &item);

            std::wstring wPeriod = StringToWString(periodStr);
            ListView_SetItemText(hList, row, 1, (LPWSTR)wPeriod.c_str());
            std::wstring wScore = StringToWString(scoreStr);
            ListView_SetItemText(hList, row, 2, (LPWSTR)wScore.c_str());
            std::wstring wLevel = StringToWString(levelStr);
            ListView_SetItemText(hList, row, 3, (LPWSTR)wLevel.c_str());
            row++;
        }
        SendMessage(hDlg, WM_SIZE, 0, 0);
        return (INT_PTR)TRUE;
    }
    case WM_SIZE: {
        HWND hChart = GetDlgItem(hDlg, IDC_ANALYZE_CHART);
        HWND hList = GetDlgItem(hDlg, IDC_ANALYZE_LIST);
        HWND hClose = GetDlgItem(hDlg, IDOK);

        RECT rc;
        GetClientRect(hDlg, &rc);
        int w = rc.right - rc.left;
        int h = rc.bottom - rc.top;

        // 调整图表区域：占上方约 2/3 高度，底部留 100 像素
        int chartHeight = (int)(h * 0.70);// 图表高度（占窗口高度70%）
        SetWindowPos(hChart, nullptr, 5, 5, w - 10, chartHeight, SWP_NOZORDER);

        // 调整列表区域：在其下方，占据剩余空间（底部留 30 像素给关闭按钮）
        int listTop = chartHeight + 5;
        int listHeight = h - listTop - 80;// 列表顶部离图表底部的间距
        SetWindowPos(hList, nullptr, 5, listTop, w - 10, listHeight, SWP_NOZORDER);

        // 调整关闭按钮：放在右下角
        int btnW = 70, btnH = 25;
        SetWindowPos(hClose, nullptr, w - btnW - 10, h - btnH - 10, btnW, btnH, SWP_NOZORDER);

        return TRUE;
    }
    case WM_DRAWITEM: {
        if (wParam == IDC_ANALYZE_CHART) {
            DRAWITEMSTRUCT* dis = (DRAWITEMSTRUCT*)lParam;
            HDC hdc = dis->hDC;
            RECT rc = dis->rcItem;
            int width = rc.right - rc.left;
            int height = rc.bottom - rc.top;

            // 白色背景
            FillRect(hdc, &rc, (HBRUSH)GetStockObject(WHITE_BRUSH));

            // 获取投入度数据（带缓存）
            const std::vector<PeriodScore>& filtered = GetAnalyzeScores();

            // 寻找得分范围
            double minScore = 0, maxScore = 0;
            for (const auto& s : filtered) {
                if (s.score < minScore) minScore = s.score;
                if (s.score > maxScore) maxScore = s.score;
            }
            if (minScore == maxScore) { minScore -= 10; maxScore += 10; }
            double scoreRange = maxScore - minScore;

            // 绘图区域边界
            int leftMargin = 50, rightMargin = 20, topMargin = 20, bottomMargin = 40;
            int chartLeft = leftMargin;
            int chartRight = width - rightMargin;
            int chartTop = topMargin;
            int chartBottom = height - bottomMargin;

            // 坐标轴边框
            HPEN axisPen = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
            SelectObject(hdc, axisPen);
            Rectangle(hdc, chartLeft, chartTop, chartRight, chartBottom);

            // 收集所有日期（排序）
            std::vector<std::string> dates;
            for (const auto& s : filtered) {
                if (std::find(dates.begin(), dates.end(), s.date) == dates.end())
                    dates.push_back(s.date);
            }
            std::sort(dates.begin(), dates.end());

            // 绘制网格和纵轴刻度（5条水平线）
            for (int i = 0; i <= 4; ++i) {
                int y = chartTop + (chartBottom - chartTop) * i / 4;
                MoveToEx(hdc, chartLeft, y, nullptr);
                LineTo(hdc, chartRight, y);

                double val = maxScore - scoreRange * i / 4.0;
                char buf[32];
                snprintf(buf, sizeof(buf), "%.0f", val);
                SetBkMode(hdc, TRANSPARENT);
                TextOutA(hdc, 5, y - 5, buf, (int)strlen(buf));
            }

            // 绘制横轴日期（智能间隔，避免文字重叠）
            SetBkMode(hdc, TRANSPARENT);
            if (dates.size() >= 1) {
                // 计算图表绘制区域的像素宽度
                int chartWidth = chartRight - chartLeft;
                // 一个 "YYYY-MM-DD" 文本大约需要 120 像素宽度（可根据实际字体大小微调）
                int maxLabels = chartWidth / 120;
                if (maxLabels < 2) maxLabels = 2; // 兜底：至少显示2个刻度

                // 计算步长（每隔几个数据点画一个标签和竖线）
                int labelStep = 1;
                if ((int)dates.size() > maxLabels) {
                    labelStep = (int)dates.size() / maxLabels;
                }

                double xStep = dates.size() > 1 ? (double)chartWidth / (dates.size() - 1) : 0;

                for (size_t i = 0; i < dates.size(); ++i) {
                    int x = chartLeft + (int)(i * xStep);

                    // 按步长绘制竖网格线和日期文字，确保最后一天总是显示
                    if (i % labelStep == 0 || i == dates.size() - 1) {
                        // 竖网格线
                        MoveToEx(hdc, x, chartTop, nullptr);
                        LineTo(hdc, x, chartBottom);

                        // 设置文字水平居中对齐（免去手动减去一半文字宽度的麻烦）
                        SetTextAlign(hdc, TA_CENTER | TA_TOP);
                        TextOutA(hdc, x, chartBottom + 5, dates[i].c_str(), (int)dates[i].size());
                    }
                }
                // 恢复默认左对齐，避免影响后面图例的绘制
                SetTextAlign(hdc, TA_LEFT | TA_TOP);
            }

            // 绘制三条折线（上午/下午/晚上）
            const COLORREF colors[3] = { RGB(255, 0, 0), RGB(0, 128, 0), RGB(0, 0, 255) };
            const wchar_t* legend[3] = { L"上午", L"下午", L"晚上" };

            for (int p = 0; p < 3; ++p) {
                // 收集该时段数据，按日期排序
                std::vector<std::pair<std::string, double>> series;
                for (const auto& s : filtered) {
                    if (s.period == p) series.push_back({ s.date, s.score });
                }
                if (series.empty()) continue;

                std::sort(series.begin(), series.end());
                HPEN pen = CreatePen(PS_SOLID, 2, colors[p]);
                SelectObject(hdc, pen);

                // 计算 x 坐标
                for (size_t i = 0; i < series.size(); ++i) {
                    int dateIndex = std::find(dates.begin(), dates.end(), series[i].first) - dates.begin();
                    int x;
                    if (dates.size() > 1)
                        x = chartLeft + (int)(dateIndex * (chartRight - chartLeft) / (dates.size() - 1));
                    else
                        x = chartLeft + (chartRight - chartLeft) / 2;

                    int y = chartBottom - (int)((series[i].second - minScore) / scoreRange * (chartBottom - chartTop));

                    if (i == 0) MoveToEx(hdc, x, y, nullptr);
                    else LineTo(hdc, x, y);
                }
                DeleteObject(pen);
            }

            // 图例
            SetBkMode(hdc, TRANSPARENT);
            for (int i = 0; i < 3; ++i) {
                HPEN pen = CreatePen(PS_SOLID, 2, colors[i]);
                SelectObject(hdc, pen);
                MoveToEx(hdc, chartLeft + 10, chartTop + 5 + i * 15, nullptr);
                LineTo(hdc, chartLeft + 30, chartTop + 5 + i * 15);
                DeleteObject(pen);
                TextOutW(hdc, chartLeft + 35, chartTop + i * 15, legend[i], (int)wcslen(legend[i]));
            }   

            DeleteObject(axisPen);
            return (INT_PTR)TRUE;
        }
        break;
    }
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, LOWORD(wParam));
            return (INT_PTR)TRUE;
        }
        break;
    }
    return (INT_PTR)FALSE;
}