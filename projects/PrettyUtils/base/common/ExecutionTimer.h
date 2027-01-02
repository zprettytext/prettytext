#pragma once

class PRETTYTEXT_CLASS ExecutionTimer
{
  public:
    explicit ExecutionTimer(const std::string &function_name)
        : function_name_(function_name)
    {
        start_time_ = std::chrono::high_resolution_clock::now();
        openLogFile();
    }

    ~ExecutionTimer()
    {
        auto end_time = std::chrono::high_resolution_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end_time - start_time_).count();

        // Log execution time
        logExecutionTime(function_name_, duration);
    }

    // Static method to close the log file (can be called when application exits)
    static void closeLogFile()
    {
        if (log_stream_.is_open()) {
            log_stream_.close();
        }
    }

  private:
    static std::ofstream log_stream_;

    // Instance members
    std::string function_name_;
    std::chrono::high_resolution_clock::time_point start_time_;

    static void openLogFile()
    {
        if (!log_stream_.is_open()) {
            log_stream_.open("prettytext_performance.log", std::ios_base::app);
            if (!log_stream_.is_open()) {
                std::cerr << "Error: Could not open log file for writing: " << "prettytext_performance.log" << std::endl;
            }
        }
    }

    static void logExecutionTime(const std::string &function_name, long long duration)
    {
        if (log_stream_.is_open()) {
            // Get current timestamp
            auto now        = std::chrono::system_clock::now();
            auto time_t_now = std::chrono::system_clock::to_time_t(now);
            std::tm local_tm;
            localtime_s(&local_tm, &time_t_now); // Thread-safe version on Windows

            char time_buffer[100];
            std::strftime(time_buffer, sizeof(time_buffer), "%Y-%m-%d %H:%M:%S", &local_tm);

            // Write execution time to log
            log_stream_ << "[" << time_buffer << "] "
                        << "Function '" << function_name << "' executed in " << duration << " ms" << std::endl;
        }
    }
};



