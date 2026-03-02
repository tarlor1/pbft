#include "database.h"
#include "pbft_server.h"
#include <iostream>
#include <sstream>

PBFTDatabase::PBFTDatabase(const std::string& db_path) 
    : db_(nullptr), db_path_(db_path) {
}

PBFTDatabase::~PBFTDatabase() {
    if (db_) {
        sqlite3_close(db_);
    }
}

bool PBFTDatabase::Initialize() {
    int rc = sqlite3_open(db_path_.c_str(), &db_);
    if (rc != SQLITE_OK) {
        std::cerr << "Failed to open database: " << sqlite3_errmsg(db_) << std::endl;
        return false;
    }

    return CreateTables();
}

bool PBFTDatabase::CreateTables() {
    // Table 1: CommandLog (renamed from ConsensusLog)
    const char* command_log_table = R"(
        CREATE TABLE IF NOT EXISTS CommandLog (
            seq_num INTEGER PRIMARY KEY,
            view_num INTEGER NOT NULL,
            status TEXT CHECK(status IN ('PP', 'P', 'C', 'E', 'X')),
            client_request BLOB NOT NULL,
            pp_message BLOB,
            prepare_proof BLOB,
            reply_data BLOB
        );
    )";

    // Table 2: Datastore (Banking State)
    const char* datastore_table = R"(
        CREATE TABLE IF NOT EXISTS Datastore (
            client_id TEXT PRIMARY KEY,
            balance INTEGER DEFAULT 10
        );
    )";

    // Table 3: ViewChangeHistory
    const char* view_change_history_table = R"(
        CREATE TABLE IF NOT EXISTS ViewChangeHistory (
            view_num INTEGER PRIMARY KEY,
            new_view_message BLOB NOT NULL,
            received_vc_proof TEXT
        );
    )";

    return ExecuteSQL(command_log_table) &&
           ExecuteSQL(datastore_table) &&
           ExecuteSQL(view_change_history_table);
}

bool PBFTDatabase::ExecuteSQL(const std::string& sql) {
    char* err_msg = nullptr;
    int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &err_msg);

    if (rc != SQLITE_OK) {
        std::cerr << "SQL error: " << err_msg << std::endl;
        sqlite3_free(err_msg);
        return false;
    }

    return true;
}

std::string PBFTDatabase::StatusToString(Status status) {
    switch (status) {
        case Status::PrePrepared: return "PP";
        case Status::Prepared: return "P";
        case Status::Committed: return "C";
        case Status::Executed: return "E";
        case Status::X: return "X";
        default: return "X";
    }
}

Status PBFTDatabase::StringToStatus(const std::string& status_str) {
    if (status_str == "PP") return Status::PrePrepared;
    if (status_str == "P") return Status::Prepared;
    if (status_str == "C") return Status::Committed;
    if (status_str == "E") return Status::Executed;
    return Status::X;
}

bool PBFTDatabase::InsertCommandEntry(int seq_num, int view_num, const Status& status,
                                       const std::string& client_request, const std::string& pp_message) {
    const char* sql = R"(
        INSERT OR REPLACE INTO CommandLog (seq_num, view_num, status, client_request, pp_message)
        VALUES (?, ?, ?, ?, ?);
    )";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        std::cerr << "Failed to prepare statement: " << sqlite3_errmsg(db_) << std::endl;
        return false;
    }

    sqlite3_bind_int(stmt, 1, seq_num);
    sqlite3_bind_int(stmt, 2, view_num);
    sqlite3_bind_text(stmt, 3, StatusToString(status).c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_blob(stmt, 4, client_request.data(), static_cast<int>(client_request.size()), SQLITE_TRANSIENT);
    sqlite3_bind_blob(stmt, 5, pp_message.data(), static_cast<int>(pp_message.size()), SQLITE_TRANSIENT);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return rc == SQLITE_DONE;
}

bool PBFTDatabase::UpdateCommandStatus(int seq_num, const std::string& status) {
    const char* sql = "UPDATE CommandLog SET status = ? WHERE seq_num = ?;";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return false;

    sqlite3_bind_text(stmt, 1, status.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, seq_num);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return rc == SQLITE_DONE;
}

bool PBFTDatabase::UpdatePrepareProof(int seq_num, const std::map<int, pbft::PrepareRequest>& prepare_messages) {
    const char* sql = "UPDATE CommandLog SET prepare_proof = ? WHERE seq_num = ?;";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return false;
    
	pbft::PrepareCertificate cert;
    for (const auto& [node_id, prepare_msg] : prepare_messages) {
		cert.add_votes()->CopyFrom(prepare_msg);
	}
	std::string prepare_proof = cert.SerializeAsString();
    sqlite3_bind_blob(stmt, 1, prepare_proof.data(), static_cast<int>(prepare_proof.size()), SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, seq_num);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return rc == SQLITE_DONE;
}

bool PBFTDatabase::UpdateReplyData(int seq_num, const std::string& reply_data) {
    const char* sql = "UPDATE CommandLog SET reply_data = ? WHERE seq_num = ?;";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return false;

    sqlite3_bind_blob(stmt, 1, reply_data.data(), static_cast<int>(reply_data.size()), SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 2, seq_num);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return rc == SQLITE_DONE;
}

std::optional<CommandEntry> PBFTDatabase::GetCommandEntry(int seq_num) {
    const char* sql = "SELECT * FROM CommandLog WHERE seq_num = ?;";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return std::nullopt;

    sqlite3_bind_int(stmt, 1, seq_num);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        CommandEntry entry;
        entry.seq_num_ = sqlite3_column_int(stmt, 0);
        entry.view_number_ = sqlite3_column_int(stmt, 1);
        entry.status_ = StringToStatus(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2)));

        // Deserialize client_request BLOB
        const void* client_req_blob = sqlite3_column_blob(stmt, 3);
        int client_req_size = sqlite3_column_bytes(stmt, 3);
        if (client_req_blob && client_req_size > 0) {
            std::string serialized(static_cast<const char*>(client_req_blob), client_req_size);
            entry.request_.ParseFromString(serialized);
        }

        // Deserialize pp_message BLOB
        const void* pp_blob = sqlite3_column_blob(stmt, 4);
        int pp_size = sqlite3_column_bytes(stmt, 4);
        if (pp_blob && pp_size > 0) {
            std::string serialized(static_cast<const char*>(pp_blob), pp_size);
            entry.preprepare_info.ParseFromString(serialized);
        }

        // Deserialize prepare_proof BLOB (collection of PrepareRequest messages)
        const void* prepare_blob = sqlite3_column_blob(stmt, 5);
        int prepare_size = sqlite3_column_bytes(stmt, 5);
        if (prepare_blob && prepare_size > 0) {
            pbft::PrepareCertificate cert; 
			if (cert.ParseFromArray(prepare_blob, prepare_size)) {
                for (const auto& vote : cert.votes()) {
                    entry.prepare_messages_[vote.node_id()] = vote;
                }
            }
        }

        // Deserialize reply_data BLOB
        const void* reply_blob = sqlite3_column_blob(stmt, 6);
        int reply_size = sqlite3_column_bytes(stmt, 6);
        if (reply_blob && reply_size > 0) {
            std::string serialized(static_cast<const char*>(reply_blob), reply_size);
            entry.reply_.ParseFromString(serialized);
        }

        sqlite3_finalize(stmt);
        return entry;
    }

    sqlite3_finalize(stmt);
    return std::nullopt;
}

std::vector<CommandEntry> PBFTDatabase::GetAllCommandEntries() {
    std::vector<CommandEntry> commands;
    const char* sql = "SELECT * FROM CommandLog ORDER BY seq_num;";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return commands;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        CommandEntry entry;
        entry.seq_num_ = sqlite3_column_int(stmt, 0);
        entry.view_number_ = sqlite3_column_int(stmt, 1);
        entry.status_ = StringToStatus(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2)));

        // Deserialize client_request BLOB
        const void* client_req_blob = sqlite3_column_blob(stmt, 3);
        int client_req_size = sqlite3_column_bytes(stmt, 3);
        if (client_req_blob && client_req_size > 0) {
            std::string serialized(static_cast<const char*>(client_req_blob), client_req_size);
            entry.request_.ParseFromString(serialized);
        }

        // Deserialize pp_message BLOB
        const void* pp_blob = sqlite3_column_blob(stmt, 4);
        int pp_size = sqlite3_column_bytes(stmt, 4);
        if (pp_blob && pp_size > 0) {
            std::string serialized(static_cast<const char*>(pp_blob), pp_size);
            entry.preprepare_info.ParseFromString(serialized);
        }
        
        // Deserialize prepare_proof BLOB (collection of PrepareRequest messages)
        const void* prepare_blob = sqlite3_column_blob(stmt, 5);
        int prepare_size = sqlite3_column_bytes(stmt, 5);
        if (prepare_blob && prepare_size > 0) {
            pbft::PrepareCertificate cert;
            if (cert.ParseFromArray(prepare_blob, prepare_size)) {
                for (const auto& vote : cert.votes()) {
                    entry.prepare_messages_[vote.node_id()] = vote;
                }
            }
        }

        // Deserialize reply_data BLOB
        const void* reply_blob = sqlite3_column_blob(stmt, 6);
        int reply_size = sqlite3_column_bytes(stmt, 6);
        if (reply_blob && reply_size > 0) {
            std::string serialized(static_cast<const char*>(reply_blob), reply_size);
            entry.reply_.ParseFromString(serialized);
        }

        commands.push_back(entry);
    }

    sqlite3_finalize(stmt);
    return commands;
}

int PBFTDatabase::GetLastSequenceNumber() {
    const char* sql = "SELECT MAX(seq_num) FROM CommandLog;";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return 0;

    int last_seq = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        last_seq = sqlite3_column_int(stmt, 0);
    }

    sqlite3_finalize(stmt);
    return last_seq;
}


bool PBFTDatabase::InitializeBalance(const std::string& client_id, int64_t initial_balance) {
    const char* sql = "INSERT OR IGNORE INTO Datastore (client_id, balance) VALUES (?, ?);";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return false;

    sqlite3_bind_text(stmt, 1, client_id.c_str(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 2, initial_balance);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return rc == SQLITE_DONE;
}

bool PBFTDatabase::UpdateBalance(const std::string& client_id, int64_t new_balance) {
    const char* sql = "UPDATE Datastore SET balance = ? WHERE client_id = ?;";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return false;

    sqlite3_bind_int64(stmt, 1, new_balance);
    sqlite3_bind_text(stmt, 2, client_id.c_str(), -1, SQLITE_TRANSIENT);

    rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return rc == SQLITE_DONE;
}

std::optional<int64_t> PBFTDatabase::GetBalance(const std::string& client_id) {
    const char* sql = "SELECT balance FROM Datastore WHERE client_id = ?;";

    sqlite3_stmt* stmt;
    int rc = sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) return std::nullopt;

    sqlite3_bind_text(stmt, 1, client_id.c_str(), -1, SQLITE_TRANSIENT);

    if (sqlite3_step(stmt) == SQLITE_ROW) {
        int64_t balance = sqlite3_column_int64(stmt, 0);
        sqlite3_finalize(stmt);
        return balance;
    }

    sqlite3_finalize(stmt);
    return std::nullopt;
}

bool PBFTDatabase::ExecuteTransaction(const std::string& sender, const std::string& recipient, int64_t amount) {
    char* err_msg = nullptr;
    int rc = sqlite3_exec(db_, "BEGIN TRANSACTION;", nullptr, nullptr, &err_msg);
    if (rc != SQLITE_OK) {
        sqlite3_free(err_msg);
        return false;
    }

    auto sender_balance = GetBalance(sender);
    auto recipient_balance = GetBalance(recipient);

    if (!sender_balance || !recipient_balance) {
        sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }

    if (*sender_balance < amount) {
        sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }

    if (!UpdateBalance(sender, *sender_balance - amount) ||
        !UpdateBalance(recipient, *recipient_balance + amount)) {
        sqlite3_exec(db_, "ROLLBACK;", nullptr, nullptr, nullptr);
        return false;
    }

    rc = sqlite3_exec(db_, "COMMIT;", nullptr, nullptr, &err_msg);
    if (rc != SQLITE_OK) {
        sqlite3_free(err_msg);
        return false;
    }

    return true;
}


bool PBFTDatabase::InsertViewChange(int view_num, const std::string& new_view_message, 
                                     const std::string& received_vc_proof) {

    // TODO: View change

	return true;
}

std::optional<std::string> PBFTDatabase::GetViewChangeData(int view_num) {
	// TODO: View change

	return std::nullopt;
}

std::optional<std::string> PBFTDatabase::GetLatestViewChange() {
	//TODO : View change

    return std::nullopt;
}

int PBFTDatabase::GetCurrentView() {
	//TODO: View change

    return 0;
}
