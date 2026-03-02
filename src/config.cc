#include <config.h>
#include <fstream>
#include <nlohmann/json.hpp>
#include <iostream>

ClusterConfig& ClusterConfig::GetInstance() {
	static ClusterConfig instance;
	return instance;
}

bool ClusterConfig::LoadConfig(const std::string& config_file) {
	std::ifstream file(config_file);

	if (!file.is_open()) {
		std::cerr << "CRITICAL ERROR: Could not open config file: " << config_file << std::endl;
		return false;
	}

	nlohmann::json j;

	file >> j;
	for (const auto& node : j["nodes"]) {
		NodeInfo info;
		info.node_id = node["id"].get<int>();
		info.address = node["address"].get<std::string>();
		info.port = node["port"].get<int>();
		info.public_key_path = node["public_key_path"].get<std::string>();
		info.private_key_path = node["private_key_path"].get<std::string>();
		nodes_.push_back(info);
	}

	return true;
}

const NodeInfo* ClusterConfig::GetNodeInfo(int node_id) const {
	for (const auto& node : nodes_) {
		if (node.node_id == node_id) {
			return &node;
		}
	}

	return nullptr;
}

bool ClusterConfig::LoadClientsConfig(const std::string& config_file) {
	std::ifstream file(config_file);

	if (!file.is_open()) {
		std::cerr << "CRITICAL ERROR: Could not open clients config file: " << config_file << std::endl;
		return false;
	}

	nlohmann::json j;
	file >> j;

	for (const auto& client : j["clients"]) {
		ClientInfo info;
		info.client_id = client["id"].get<std::string>();
		info.port = client["port"].get<int>();
		info.public_key_path = client["public_key_path"].get<std::string>();
		info.private_key_path = client["private_key_path"].get<std::string>();
		clients_[info.client_id] = info;
	}

	return true;
}

const ClientInfo* ClusterConfig::GetClientInfo(const std::string& client_id) const {
	auto it = clients_.find(client_id);
	if (it != clients_.end()) {
		return &it->second;
	}
	return nullptr;
}
