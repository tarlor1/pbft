#pragma once
#include <string>
#include <vector>
#include <optional>
#include <sqlite3.h>
#include "proto/pbft.grpc.pb.h"

enum class Status;
struct CommandEntry;

class PBFTDatabase {
public:
    explicit PBFTDatabase(const std::string& db_path);
    ~PBFTDatabase();

    bool Initialize();

    // CommandLog operations
    bool InsertCommandEntry(int seq_num, int view_num, const Status& status,
                            const std::string& client_request, const std::string& pp_message);
    bool UpdateCommandStatus(int seq_num, const std::string& status);
    bool UpdatePrepareProof(int seq_num, const std::map<int, pbft::PrepareRequest>& prepare_messages);
    bool UpdateReplyData(int seq_num, const std::string& reply_data);
    std::optional<CommandEntry> GetCommandEntry(int seq_num);
    std::vector<CommandEntry> GetAllCommandEntries();
    int GetLastSequenceNumber();

    // Datastore (Banking State) operations
    bool InitializeBalance(const std::string& client_id, int64_t initial_balance = 10);
    bool UpdateBalance(const std::string& client_id, int64_t new_balance);
    std::optional<int64_t> GetBalance(const std::string& client_id);
    bool ExecuteTransaction(const std::string& sender, const std::string& recipient, int64_t amount);

    // ViewChangeHistory operations
    bool InsertViewChange(int view_num, const std::string& new_view_message, 
                          const std::string& received_vc_proof);
    std::optional<std::string> GetViewChangeData(int view_num);
    std::optional<std::string> GetLatestViewChange();
    int GetCurrentView();

private:
    sqlite3* db_;
    std::string db_path_;

    bool CreateTables();
    bool ExecuteSQL(const std::string& sql);
    std::string StatusToString(Status status);
    Status StringToStatus(const std::string& status_str);
};
