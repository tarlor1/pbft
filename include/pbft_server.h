#pragma once
#include <memory>
#include <map>
#include <string>
#include "config.h"
#include "crypto.h"
#include "timer.h"
#include "database.h"
#include <grpcpp/grpcpp.h>
#include "proto/pbft.grpc.pb.h"
#include <mutex>
#include <tuple>
#include <set>

enum class Status {
	PrePrepared,
	Prepared,
	Committed,
	Executed,
	X,
};

struct CommandEntry {
	Status status_;
	int view_number_;
	int seq_num_;
	pbft::ClientRequest request_;
	pbft::PrePrepareRequest preprepare_info; // Contains the signature
	std::map<int, pbft::PrepareRequest> prepare_messages_; // (node_id, prepare_message) prepare_message contains the signature

	pbft::ReplyRequest reply_; // If it has already been executed, store the reply here for future reference
};

class PBFTServer final : public pbft::PBFTService::Service {
public: 
	explicit PBFTServer(const NodeInfo& node_info, int quorum_size, int num_nodes);
	void Run();
	~PBFTServer() override;
	
	// gRPC service methods
	grpc::Status Read(grpc::ServerContext* context, const pbft::ClientRequest* request, pbft::Ack* response) override;
	grpc::Status Transaction(grpc::ServerContext* context, const pbft::ClientRequest* request, pbft::Ack* response) override;
	grpc::Status PrePrepare(grpc::ServerContext* context, const pbft::PrePrepareRequest* request, pbft::Ack* response) override;
	
	// Only Collector will get called these two messages
	grpc::Status Prepare(grpc::ServerContext* context, const pbft::PrepareRequest* request, pbft::Ack* response) override;
	grpc::Status Commit(grpc::ServerContext* context, const pbft::CommitRequest* request, pbft::Ack* response) override;

	// All nodes will receive Prepare and Commit messages through these
	grpc::Status PrepareList(grpc::ServerContext* context, const pbft::PrepareRequestList* request, pbft::Ack* response) override;
	grpc::Status CommitList(grpc::ServerContext* context, const pbft::CommitRequestList* request, pbft::Ack* response) override;

	grpc::Status ViewChange(grpc::ServerContext* context, const pbft::ViewChangeRequest* request, pbft::Ack* response) override;
	grpc::Status NewView(grpc::ServerContext* context, const pbft::NewViewRequest* request, pbft::Ack* response) override;
	
	// Methods to broadcast messages to peers
	grpc::Status BroadcastPrePrepare(const pbft::PrePrepareRequest& msg) const;
	grpc::Status BroadcastPrepare(const pbft::PrepareRequestList& msg) const;
	grpc::Status BroadcastCommit(const pbft::CommitRequestList& msg) const;

	grpc::Status BroadcastViewChange(const pbft::ViewChangeRequest& msg) const;
	grpc::Status BroadcastNewView(const pbft::NewViewRequest& msg) const;
	
	// Methods to send to Collector
	grpc::Status SendPrepareToCollector(const pbft::PrepareRequest& msg) const;
	grpc::Status SendCommitToCollector(const pbft::CommitRequest& msg) const;

	// Method to send reply to client
	void SendReplyToClient(const pbft::ReplyRequest& request, const std::string& client_id) const;

	//

private:
	std::mutex vnum_mutex_;
	std::atomic<int> view_number_; 

	NodeInfo node_info_;
	std::map <int, std::unique_ptr<pbft::PBFTService::Stub>> peer_stubs_;
	std::map<std::string, std::unique_ptr<pbft::Client::Stub>> client_stubs_;
	
	// Initialization methods
	void InitializePeers();
	void InitializeClients();
	void InitializeKeys();
	void RunTimerMonitor();
	void InitiateViewChange();
	
	bool IsPrimary() const;
	int GetPrimaryNodeId() const;
	// Keys
	PKeyPtr node_private_key_;
	PKeyPtr node_public_key_;
	std::map<std::string, PKeyPtr> client_public_keys_;
	std::map<int, PKeyPtr> peer_public_keys_;
	
	// Database connection
	std::unique_ptr<PBFTDatabase> database_;

	// Timer
	Timer view_change_timer_;
	std::thread timer_monitor_thread_;
	std::atomic<bool> is_running_;

	int f_;
	int num_nodes_;
	
	// Command Log
	std::mutex log_mutex_;
	std::map<int, CommandEntry> command_log_;

	// Datastore (client_id, amount)
	std::map<std::string, int64_t> datastore_;

	std::set<int> pending_requests_; // List of sequence numbers of pending requests

};

