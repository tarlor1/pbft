#pragma once
#include "config.h"
#include "crypto.h"
#include <grpcpp/grpcpp.h>
#include "proto/pbft.grpc.pb.h"
#include <mutex>
#include <map>
#include <condition_variable>
#include <atomic>

struct ClientInfo;

class PBFTClient final : public pbft::Client::Service {
public : 
	explicit PBFTClient(const ClientInfo& client_info, int f, int num_nodes);
	~PBFTClient() override;

	void Run();
	bool SendReadRequest();
	bool SendTransferRequest(const std::string& recipient, int amount);

	grpc::Status PostReply(grpc::ServerContext* context, const pbft::ReplyRequest* request, pbft::Ack* response) override;

private: 
	ClientInfo client_info_;
	int f_; 
	int num_nodes_;
	int current_view_ = 0;

	PKeyPtr client_private_key_;

	std::atomic<int64_t> current_waiting_timestamp_;
	std::atomic<int> current_waiting_count_;
	std::mutex reply_mutex_;
	std::condition_variable cv_;

	// key 1: timestamp
	// key 2: result_string  
	// key 3: node_id -> signature
	std::map<int64_t, std::map<std::string, std::map<int, std::string>>> reply_collector_;

	std::map<int, std::unique_ptr<pbft::PBFTService::Stub>> node_stubs_;
	std::map<int, PKeyPtr> node_public_keys_;

	bool SendRequestWithRetry(pbft::TransactionRequest& trans, int quorum_size);
	void MulticastToAllNodes(const pbft::ClientRequest& request);
	void InitializeNodeStubs();
	void InitializeNodePublicKeys();
	void InitializeKeys();

	int64_t GetCurrentTimestamp();
	pbft::ClientRequest CreateClientRequest(const pbft::TransactionRequest& transaction);
	int GetPrimaryNodeId() const;
};

