#include "pbft_server.h"
#include <grpcpp/grpcpp.h>
#include <iostream>
#include "proto/pbft.grpc.pb.h"
#include "crypto.h"
#include "timer.h"
#include "database.h"
#include <map>

PBFTServer::PBFTServer(const NodeInfo& node_info, int f, int num_nodes) 
	: node_info_(node_info), 
	  view_number_(0), 
	  f_(f), 
	  num_nodes_(num_nodes), 
	  is_running_(true),
	  node_private_key_(nullptr, EVP_PKEY_free),
	  node_public_key_(nullptr, EVP_PKEY_free) {
	InitializePeers();
	InitializeKeys();

	// Initialize database
	std::string db_path = "pbft_node_" + std::to_string(node_info_.node_id) + ".db";
	database_ = std::make_unique<PBFTDatabase>(db_path);
	if (!database_->Initialize()) {
		throw std::runtime_error("Failed to initialize database");
	}
	std::cout << "Database initialized at: " << db_path << std::endl;

	// Initialize client balances
	ClusterConfig& config = ClusterConfig::GetInstance();
	for (const auto& [client_id, client_info] : config.GetAllClients()) {
		datastore_[client_id] = 10; 
		database_->InitializeBalance(client_id, 10);
		std::cout << "Initialized balance for " << client_id << ": 10" << std::endl;
	}

	RunTimerMonitor();
}

PBFTServer::~PBFTServer() {
	is_running_.store(false);
	if (timer_monitor_thread_.joinable()) {
		timer_monitor_thread_.join();
	}
}

bool PBFTServer::IsPrimary() const {
	return (node_info_.node_id == (view_number_ % num_nodes_));
}

int PBFTServer::GetPrimaryNodeId() const {
	return (view_number_ % num_nodes_);
}

void PBFTServer::InitializePeers() {
	ClusterConfig& config = ClusterConfig::GetInstance();
	for (const auto& peer_info : config.GetAllNodes()) {
		//if (peer_info.node_id == node_info_.node_id) continue;

		auto channel = grpc::CreateChannel(peer_info.GetFullAddress(), grpc::InsecureChannelCredentials());
		peer_stubs_[peer_info.node_id] = pbft::PBFTService::NewStub(channel);
	}
}

void PBFTServer::InitializeKeys() {
	try {
		node_private_key_ = LoadPrivateKey(node_info_.private_key_path);
		node_public_key_ = LoadPublicKey(node_info_.public_key_path);

		ClusterConfig& config = ClusterConfig::GetInstance();
		for (const auto& [client_id, client_info] : config.GetAllClients()) {
			client_public_keys_.insert_or_assign(client_id, LoadPublicKey(client_info.public_key_path));
			std::cout << "Loaded public key for client: " << client_id << std::endl;
		}

		for (const auto& peer_info : config.GetAllNodes()) {
			peer_public_keys_.insert_or_assign(peer_info.node_id, LoadPublicKey(peer_info.public_key_path));
			std::cout << "Loaded public key for peer: " << peer_info.node_id << std::endl;
		}
	}
	catch (const std::exception& e) {
		std::cerr << "Failed to initialize keys: " << e.what() << std::endl;
		throw;
	}
}

void PBFTServer::RunTimerMonitor() {
	timer_monitor_thread_ = std::thread([this]() {
		while (this->is_running_.load()) {
			if (this->view_change_timer_.HasTimedOut()) {
				std::cout << "Server " << this->node_info_.node_id << ": View change timer timed out. Initiating view change." << std::endl;

				this->InitiateViewChange();
				this->view_change_timer_.Stop();
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
		}
	);
}

void PBFTServer::Run() {
	std::string server_address = node_info_.GetFullAddress();

	grpc::ServerBuilder builder;
	builder.AddListeningPort(server_address, grpc::InsecureServerCredentials());
	builder.RegisterService(this);

	std::unique_ptr<grpc::Server> server(builder.BuildAndStart());
	std::cout << "Server listening on " << server_address << std::endl;

	server->Wait();
}

void PBFTServer::SendReplyToClient(const pbft::ReplyRequest& request, const std::string& client_id) const {
	grpc::ClientContext context; 
	pbft::Ack response;
	auto it = client_stubs_.find(client_id);
	if (it != client_stubs_.end()) {
		grpc::Status status = it->second->PostReply(&context, request, &response);
		if (!status.ok()) {
			std::cerr << "Failed to send reply to client " << client_id << ": " << status.error_message() << std::endl;
		}
	} else {
		std::cerr << "No stub found for client " << client_id << std::endl;
	}
}

grpc::Status PBFTServer::Read(grpc::ServerContext* context, const pbft::ClientRequest* request, pbft::Ack* response) {
	// Need to immediately reply to the client with the result. 
	pbft::ClientRequest client_request = *request;
	std::string client_signature = client_request.signature();
	client_request.clear_signature();

	std::string message = client_request.SerializeAsString();

	auto it = client_public_keys_.find(request->client_id());
	if (it == client_public_keys_.end()) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Unknown client ID");
	}

	EVP_PKEY* client_public_key = it->second.get();

	if (!VerifySignature(message, client_signature, client_public_key)) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Invalid signature");
	}

	pbft::ReplyRequest reply_msg;
	reply_msg.set_view_number(view_number_);
	reply_msg.set_node_id(node_info_.node_id);
	reply_msg.set_timestamp(request->timestamp());
	reply_msg.set_client_id(request->client_id());
	reply_msg.set_result(request->client_id() + ": " + std::to_string(datastore_[request->client_id()])); 
	reply_msg.set_signature(SignMessage(reply_msg.SerializeAsString(), node_private_key_.get()));
	
	SendReplyToClient(reply_msg, request->client_id());

	return grpc::Status::OK;
}

grpc::Status PBFTServer::Transaction(grpc::ServerContext* context, const pbft::ClientRequest* request, pbft::Ack* response) {
	pbft::ClientRequest client_request = *request;
	std::string client_signature = client_request.signature();
	client_request.clear_signature();

	std::string message = client_request.SerializeAsString();

	auto it = client_public_keys_.find(request->client_id());
	if (it == client_public_keys_.end() ) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Unknown client ID");
	}
	
	EVP_PKEY* client_public_key = it->second.get();
	
	if (!VerifySignature(message, client_signature, client_public_key)) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Invalid signature");
	}

	// If duplicate request, check if it has been executed already and send the reply message
	std::lock_guard<std::mutex> lock(log_mutex_);
	for (const auto& [seq_num, command_entry] : command_log_) {
		if (command_entry.request_.client_id() == request->client_id() && command_entry.request_.timestamp() == request->timestamp()) {
			if (command_entry.status_ == Status::Executed) {
				SendReplyToClient(command_entry.reply_, request->client_id());
				return grpc::Status::OK;
			}
			else {
				return grpc::Status(grpc::StatusCode::ALREADY_EXISTS, "Request is being processed");
			}
		}
	}
	
	if (!IsPrimary()) {
		view_change_timer_.Start(); 
		
		std::lock_guard<std::mutex> lock(vnum_mutex_);
		int primary_id = GetPrimaryNodeId();
		auto it = peer_stubs_.find(primary_id);
		if (it != peer_stubs_.end()) {
			grpc::ClientContext forward_context;
			pbft::Ack forward_response;
			grpc::Status status = it->second->Transaction(&forward_context, *request, &forward_response);

			if (status.ok()) {
				std::cout << "Node " << node_info_.node_id << ": Forwarded transaction to primary " << primary_id << std::endl;
			} else {
				std::cerr << "Node " << node_info_.node_id << ": Failed to forward to primary: " << status.error_message() << std::endl;
			}
		}

		return grpc::Status::OK;
	}
	
	pbft::PrePrepareRequest pre_prepare_msg;
	pre_prepare_msg.set_view_number(view_number_);
	int seq_num = static_cast<int>(command_log_.size()) + 1;
	pre_prepare_msg.set_sequence_number(seq_num); 
		
	pre_prepare_msg.mutable_message()->CopyFrom(*request); // Need the signature
	std::string client_request_hash = CalculateSHA256(message);
	std::string to_sign = std::to_string(view_number_) + std::to_string(seq_num) + client_request_hash;
	pre_prepare_msg.set_signature(SignMessage(to_sign, node_private_key_.get()));
	
	std::cout << "Node " << node_info_.node_id << ": Recieved message for client request with sequence number " << seq_num << std::endl;
	BroadcastPrePrepare(pre_prepare_msg);
	
	return grpc::Status::OK;
}

grpc::Status PBFTServer::BroadcastPrePrepare(const pbft::PrePrepareRequest& msg) const {

	for (const auto& [peer_id, stub] : peer_stubs_) {
		grpc::ClientContext context;
		pbft::Ack response;
		grpc::Status status = stub->PrePrepare(&context, msg, &response);
		if (!status.ok()) {
			std::cerr << "Failed to broadcast PrePrepare to node " << peer_id << ": " << status.error_message() << std::endl;
		}
	}
	return grpc::Status::OK;
}

grpc::Status PBFTServer::PrePrepare(grpc::ServerContext* context, const pbft::PrePrepareRequest* request, pbft::Ack* response) {
	// TODO: start the timer if you are not primary and add this to pending requests so you know if you should restart the timer
	// Once it receives a PrePrepare message, 
	// It needs to verify the signature from the leader
	pbft::PrePrepareRequest pre_prepare_msg = *request;
	std::string signature = pre_prepare_msg.signature();
	pre_prepare_msg.clear_signature();
	
	std::string serializied_pre_prepare = pre_prepare_msg.SerializeAsString();

	int primary_id = GetPrimaryNodeId();
	auto it = peer_public_keys_.find(primary_id);
	if (it == peer_public_keys_.end()) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Unknown client ID");
	}

	EVP_PKEY* primary_public_key = it->second.get();

	if (!VerifySignature(serializied_pre_prepare, signature, primary_public_key)) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Invalid signature");
	}
	
	// Update the command log with the new PrePrepare message and set its status to PrePrepared
	std::lock_guard<std::mutex> lock(log_mutex_);
	
	auto log_it = command_log_.find(pre_prepare_msg.sequence_number());
	if (log_it != command_log_.end() && log_it->second.status_ > Status::PrePrepared) {
		return grpc::Status(grpc::StatusCode::ALREADY_EXISTS, "PrePrepare message with this sequence number already exists");
	}
	
	CommandEntry entry;
	entry.status_ = Status::PrePrepared;
	entry.view_number_ = pre_prepare_msg.view_number();
	entry.seq_num_ = pre_prepare_msg.sequence_number();
	entry.request_.CopyFrom(pre_prepare_msg.message());
	entry.preprepare_info.CopyFrom(pre_prepare_msg);

	command_log_[pre_prepare_msg.sequence_number()] = entry;

	
	// Update the database with the new command and set its status to PrePrepared
	bool success = database_->InsertCommandEntry(pre_prepare_msg.sequence_number(), pre_prepare_msg.view_number(), Status::PrePrepared, pre_prepare_msg.message().SerializeAsString(), serializied_pre_prepare);
	if (!success) {
		std::cerr << "Failed to insert command entry into database for sequence number " << pre_prepare_msg.sequence_number() << std::endl;
		return grpc::Status(grpc::StatusCode::INTERNAL, "Database error");
	}

	// Send Prepare message to primary 
	pbft::PrepareRequest prepare_msg;
	prepare_msg.set_view_number(pre_prepare_msg.view_number());
	prepare_msg.set_sequence_number(pre_prepare_msg.sequence_number());
	prepare_msg.set_node_id(node_info_.node_id);

	std::string client_digest = CalculateSHA256(pre_prepare_msg.message().SerializeAsString());
	prepare_msg.set_client_digest(client_digest);
	prepare_msg.set_signature(SignMessage(std::to_string(prepare_msg.view_number()) + std::to_string(prepare_msg.sequence_number()) + client_digest + std::to_string(prepare_msg.node_id()), node_private_key_.get()));


	if (!SendPrepareToCollector(prepare_msg).ok()) {
		std::cerr << "Failed to send Prepare message to collector for sequence number " << prepare_msg.sequence_number() << std::endl;
		return grpc::Status(grpc::StatusCode::INTERNAL, "Failed to send Prepare message to collector");
	}
	
	// Start view change timer 
	if (!IsPrimary()) {
		view_change_timer_.Start();
		pending_requests_.insert(pre_prepare_msg.sequence_number());
	}

	return grpc::Status::OK;
}

grpc::Status PBFTServer::SendPrepareToCollector(const pbft::PrepareRequest& msg) const {

	// Collector is Primary
	int primary_id = GetPrimaryNodeId();
	auto it = peer_stubs_.find(primary_id);
	if (it == peer_stubs_.end()) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Unknown primary node ID");
	}

	grpc::ClientContext context;
	pbft::Ack response;
	grpc::Status status = it->second->Prepare(&context, msg, &response);
	if (!status.ok()) {
		std::cerr << "Failed to send Prepare to collector (primary node " << primary_id << "): " << status.error_message() << std::endl;
		return grpc::Status(grpc::StatusCode::INTERNAL, "Failed to send Prepare to collector");
	}

	return grpc::Status::OK;
}

grpc::Status PBFTServer::Prepare(grpc::ServerContext* context, const pbft::PrepareRequest* request, pbft::Ack* response) {
	
	// TODO: this
	
	// This is the request that the collector receives, so it needs to verify the signature
	
	// Verify Signature of the prepare message 
	pbft::PrepareRequest prepare_msg = *request;
	std::string signature = prepare_msg.signature();
	prepare_msg.clear_signature();

	std::string serialized_prepare = prepare_msg.SerializeAsString();
	auto it = peer_public_keys_.find(prepare_msg.node_id());
	if (it == peer_public_keys_.end()) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Unknown node ID");
	}

	EVP_PKEY* sender_public_key = it->second.get();
	if (!VerifySignature(serialized_prepare, signature, sender_public_key)) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Invalid signature");
	}
	
	std::lock_guard<std::mutex> lock(log_mutex_);
	// Verify that the digest, view number, and sequence number match the corresponding PrePrepare message in the command log
	auto log_it = command_log_.find(prepare_msg.sequence_number());
	if (log_it == command_log_.end() || log_it->second.status_ < Status::PrePrepared) {
		return grpc::Status(grpc::StatusCode::NOT_FOUND, "No corresponding PrePrepare message found for this Prepare message");
	}

	auto& command_entry = log_it->second;
	pbft::ClientRequest client_request = command_entry.request_; //Create a copy of it. 
	client_request.clear_signature();
	std::string client_request_hash = CalculateSHA256(client_request.SerializeAsString());
	
	if (command_entry.view_number_ != prepare_msg.view_number() || command_entry.seq_num_ != prepare_msg.sequence_number() || client_request_hash != prepare_msg.client_digest()) {
		return grpc::Status(grpc::StatusCode::INVALID_ARGUMENT, "Digest, view number, or sequence number do not match the corresponding PrePrepare message");
	}

	// Add to the command log 
	// Don't know if I should add to database as well since we still need 2f + 1 prepares to commit. 
	command_entry.prepare_messages_[request->node_id()] = *request;

	// Check if we just hit 2f+1
	if (command_entry.prepare_messages_.size() == (2 * f_ + 1)) {
		pbft::PrepareRequestList prepare_list;
		prepare_list.set_view_number(request->view_number());
		prepare_list.set_sequence_number(request->sequence_number());
		prepare_list.set_client_digest(request->client_digest());

		for (auto const& [id, msg] : command_entry.prepare_messages_) {
			prepare_list.add_votes()->CopyFrom(msg);
		}

		BroadcastPrepare(prepare_list);
	}

	return grpc::Status::OK;

}

grpc::Status PBFTServer::BroadcastPrepare(const pbft::PrepareRequestList& msg) const {

	// TODO: this
	return grpc::Status::OK;
}

grpc::Status PBFTServer::PrepareList(grpc::ServerContext* context, const pbft::PrepareRequestList* request, pbft::Ack* response) {
	return grpc::Status::OK;
}

grpc::Status PBFTServer::SendCommitToCollector(const pbft::CommitRequest& msg) const {

	return grpc::Status::OK;
}
grpc::Status PBFTServer::Commit(grpc::ServerContext* context, const pbft::CommitRequest* request, pbft::Ack* response) {
	
	// TODO: this
	return grpc::Status::OK;
}

grpc::Status PBFTServer::BroadcastCommit(const pbft::CommitRequestList& msg) const {

	// TODO: this
	return grpc::Status::OK;
}

grpc::Status PBFTServer::CommitList(grpc::ServerContext* context, const pbft::CommitRequestList* request, pbft::Ack* response) {
	return grpc::Status::OK;
}


grpc::Status PBFTServer::ViewChange(grpc::ServerContext* context, const pbft::ViewChangeRequest* request, pbft::Ack* response) {
	
	// TODO: this
	return grpc::Status::OK;
}

grpc::Status PBFTServer::NewView(grpc::ServerContext* context, const pbft::NewViewRequest* request, pbft::Ack* response) {
	
	// TODO: this
	return grpc::Status::OK;
}



grpc::Status PBFTServer::BroadcastViewChange(const pbft::ViewChangeRequest& msg) const {

	// TODO: this
	return grpc::Status::OK;
}

grpc::Status PBFTServer::BroadcastNewView(const pbft::NewViewRequest& msg) const {

	// TODO: this
	return grpc::Status::OK;
}

void PBFTServer::InitiateViewChange() {}
