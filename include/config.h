#pragma once
#include <string>
#include <vector>
#include <map>


struct NodeInfo {
	int node_id = 0;
	std::string address;
	int port = 0;
	std::string public_key_path;
	std::string private_key_path;

	NodeInfo() = default;

	std::string GetFullAddress() const {
		return address + ":" + std::to_string(port);
	}
};

struct ClientInfo {
	std::string client_id;
	int port = 0;
	std::string public_key_path;
	std::string private_key_path;
};

class ClusterConfig {
public: 
	static ClusterConfig& GetInstance();

	bool LoadConfig(const std::string& config_file);
	bool LoadClientsConfig(const std::string& config_file);
	const std::vector<NodeInfo>& GetAllNodes() const { return nodes_; }
	const NodeInfo* GetNodeInfo(int node_id) const;
	const std::map<std::string, ClientInfo>& GetAllClients() const { return clients_; }
	const ClientInfo* GetClientInfo(const std::string& client_id) const;
	int CurrentNodeId() const { return current_node_id_;}
	void SetNodeId(int node_id) { current_node_id_ = node_id; }

	void PrintLog(int node_id);
	void PrintDB();
	void PrintStatus(int seq_num);
	void PrintView();

private: 
	int current_node_id_ = -1;
	std::vector<NodeInfo> nodes_;
	std::map<std::string, ClientInfo> clients_;
	ClusterConfig() = default;
};
