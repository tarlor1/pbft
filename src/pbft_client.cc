#include "pbft_client.h"
#include <iostream>
#include <chrono>
#include "crypto.h"

PBFTClient::PBFTClient(const ClientInfo& client_info, int f, int num_nodes)
	: client_info_(client_info),
	  f_(f),
	  num_nodes_(num_nodes),
	  client_private_key_(nullptr, EVP_PKEY_free),
	  current_waiting_timestamp_(-1),
	  current_waiting_count_(0) {

	InitializeKeys();
	InitializeNodeStubs();
	InitializeNodePublicKeys();
}

PBFTClient::~PBFTClient() {
}

void PBFTClient::InitializeKeys() {
	client_private_key_ = LoadPrivateKey(client_info_.private_key_path);
	std::cout << "Client " << client_info_.client_id << ": Loaded private key" << std::endl;
}

void PBFTClient::InitializeNodeStubs() {
	ClusterConfig& config = ClusterConfig::GetInstance();
	for (const auto& node_info : config.GetAllNodes()) {
		auto channel = grpc::CreateChannel(node_info.GetFullAddress(), grpc::InsecureChannelCredentials());
		node_stubs_[node_info.node_id] = pbft::PBFTService::NewStub(channel);
		std::cout << "Client " << client_info_.client_id << ": Connected to node " << node_info.node_id << std::endl;
	}
}

void PBFTClient::InitializeNodePublicKeys() {
	ClusterConfig& config = ClusterConfig::GetInstance();
	for (const auto& node_info : config.GetAllNodes()) {
		node_public_keys_.insert_or_assign(node_info.node_id, LoadPublicKey(node_info.public_key_path));
		std::cout << "Client " << client_info_.client_id << ": Loaded public key for node " << node_info.node_id << std::endl;
	}
}

int64_t PBFTClient::GetCurrentTimestamp() {
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::system_clock::now().time_since_epoch()
	).count();
}

int PBFTClient::GetPrimaryNodeId() const {
	return current_view_ % num_nodes_;
}

pbft::ClientRequest PBFTClient::CreateClientRequest(const pbft::TransactionRequest& transaction) {
	pbft::ClientRequest request;
	request.set_client_id(client_info_.client_id);
	request.set_timestamp(GetCurrentTimestamp());
	request.mutable_transaction()->CopyFrom(transaction);

	std::string message = request.SerializeAsString();
	std::string signature = SignMessage(message, client_private_key_.get());
	request.set_signature(signature);

	return request;
}

void PBFTClient::Run() {
	std::string client_address = "localhost:" + std::to_string(client_info_.port);

	grpc::ServerBuilder builder;
	builder.AddListeningPort(client_address, grpc::InsecureServerCredentials());
	builder.RegisterService(this);

	std::unique_ptr<grpc::Server> server(builder.BuildAndStart());
	std::cout << "Client " << client_info_.client_id << " listening on " << client_address << std::endl;

	server->Wait();
}

void PBFTClient::MulticastToAllNodes(const pbft::ClientRequest& request) {
	std::cout << "Client " << client_info_.client_id << ": Multicasting to all nodes (leader failure suspected)" << std::endl;
	for (const auto& [node_id, stub] : node_stubs_) {
		grpc::ClientContext context;
		pbft::Ack response;
		stub->Transaction(&context, request, &response);
	}
}

bool PBFTClient::SendReadRequest() {
	pbft::TransactionRequest transaction;
	transaction.set_sender(client_info_.client_id);
	transaction.set_recipient("");
	transaction.set_amount(0);
	transaction.set_type(pbft::ClientRequestType::READ);

	pbft::ClientRequest request = CreateClientRequest(transaction);
	int64_t timestamp = request.timestamp();

	std::cout << "Client " << client_info_.client_id << ": Multicasting read request (timestamp: " << timestamp << ")" << std::endl;

	for (const auto& [node_id, stub] : node_stubs_) {
		grpc::ClientContext context;
		pbft::Ack response;
		stub->Read(&context, request, &response);
	}

	std::unique_lock<std::mutex> lock(reply_mutex_);
	current_waiting_timestamp_.store(timestamp);
	current_waiting_count_.store(2 * f_ + 1);

	// Check if already have quorum
	for (const auto& [result, voters] : reply_collector_[timestamp]) {
		if (voters.size() >= static_cast<size_t>(2 * f_ + 1)) {
			std::cout << "Client " << client_info_.client_id << ": Read confirmed - " << result << std::endl;
			return true;
		}
	}

	// Wait with timeout
	bool success = cv_.wait_for(lock, std::chrono::milliseconds(5000), [this, timestamp]() {
		for (const auto& [result, voters] : reply_collector_[timestamp]) {
			if (voters.size() >= static_cast<size_t>(2 * f_ + 1)) {
				return true;
			}
		}
		return false;
	});

	if (success) {
		for (const auto& [result, voters] : reply_collector_[timestamp]) {
			if (voters.size() >= static_cast<size_t>(2 * f_ + 1)) {
				std::cout << "Client " << client_info_.client_id << ": Read confirmed - " << result << std::endl;
				return true;
			}
		}
	}

	lock.unlock();

	// Retry as standard read-write request
	std::cout << "Client " << client_info_.client_id << ": Read timed out, retry as standard read-write request" << std::endl;
	return SendRequestWithRetry(transaction, f_ + 1);
}

bool PBFTClient::SendRequestWithRetry(pbft::TransactionRequest& trans, int quorum_size) {
	int retry_count = 0;
	const int MAX_RETRIES = 3;
	const int TIMEOUT_MS = 5000;

	while (retry_count < MAX_RETRIES) {
		pbft::ClientRequest request = CreateClientRequest(trans);
		int64_t ts = request.timestamp();

		std::cout << "Client " << client_info_.client_id << ": Sending request (timestamp: " << ts 
				  << ", type: " << (trans.type() == pbft::ClientRequestType::READ ? "READ" : "TRANSFER")
				  << ", retry: " << retry_count << ")" << std::endl;

		if (retry_count > 1) {
			MulticastToAllNodes(request);
		} else {
			int primary_id = GetPrimaryNodeId();
			auto it = node_stubs_.find(primary_id);
			if (it != node_stubs_.end()) {
				grpc::ClientContext context;
				pbft::Ack response;
				it->second->Transaction(&context, request, &response);
			}
		}

		std::unique_lock<std::mutex> lock(reply_mutex_);
		current_waiting_timestamp_.store(ts);
		current_waiting_count_.store(quorum_size);

		// Check if already have quorum
		for (const auto& [result, voters] : reply_collector_[ts]) {
			if (voters.size() >= static_cast<size_t>(quorum_size)) {
				std::cout << "Client " << client_info_.client_id << ": Already have quorum - " << result << std::endl;
				return true;
			}
		}

		// Wait with timeout for quorum
		bool success = cv_.wait_for(lock, std::chrono::milliseconds(TIMEOUT_MS), [this, ts, quorum_size]() {
			for (const auto& [result, voters] : reply_collector_[ts]) {
				if (voters.size() >= static_cast<size_t>(quorum_size)) {
					return true;
				}
			}
			return false;
		});

		if (success) {
			for (const auto& [result, voters] : reply_collector_[ts]) {
				if (voters.size() >= static_cast<size_t>(quorum_size)) {
					std::cout << "Client " << client_info_.client_id << ": Request confirmed - " << result << std::endl;
					return true;
				}
			}
		}

		std::cout << "Client " << client_info_.client_id << ": Request " << ts << " timed out. Retry " 
				  << (retry_count + 1) << "/" << MAX_RETRIES << std::endl;
		retry_count++;
	}

	std::cout << "Client " << client_info_.client_id << ": Request failed after " << MAX_RETRIES << " retries" << std::endl;
	return false;
}

bool PBFTClient::SendTransferRequest(const std::string& recipient, int amount) {
	pbft::TransactionRequest transaction;
	transaction.set_sender(client_info_.client_id);
	transaction.set_recipient(recipient);
	transaction.set_amount(amount);
	transaction.set_type(pbft::ClientRequestType::TRANSFER);

	return SendRequestWithRetry(transaction, f_ + 1);
}

grpc::Status PBFTClient::PostReply(grpc::ServerContext* context, const pbft::ReplyRequest* request, pbft::Ack* response) {
	std::lock_guard<std::mutex> lock(reply_mutex_);

	int64_t timestamp = request->timestamp();
	std::string result = request->result();
	int node_id = request->node_id();
	int view_number = request->view_number();
	std::string signature = request->signature();

	if (view_number > current_view_) {
		current_view_ = view_number;
		std::cout << "Client " << client_info_.client_id << ": Learned view " << current_view_ << std::endl;
	}

	// Verify signature
	pbft::ReplyRequest reply_request = *request;
	reply_request.clear_signature();
	std::string message = reply_request.SerializeAsString();

	auto it = node_public_keys_.find(node_id);
	if (it == node_public_keys_.end()) {
		return grpc::Status(grpc::StatusCode::UNAUTHENTICATED, "Unknown node");
	}

	if (!VerifySignature(message, signature, it->second.get())) {
		return grpc::Status(grpc::StatusCode::UNAUTHENTICATED, "Invalid signature");
	}

	// Store reply
	reply_collector_[timestamp][result][node_id] = signature;

	std::cout << "Client " << client_info_.client_id << ": Reply from node " << node_id 
			  << " (ts: " << timestamp << ", result: " << result << ")" << std::endl;

	// Check for quorum
	if (timestamp == current_waiting_timestamp_.load() &&
		reply_collector_[timestamp][result].size() >= static_cast<size_t>(current_waiting_count_.load())) {
		std::cout << "Client " << client_info_.client_id << ": Quorum reached (" 
				  << reply_collector_[timestamp][result].size() << " >= " << current_waiting_count_.load() << ")" << std::endl;
		cv_.notify_all();
	}

	return grpc::Status::OK;
}