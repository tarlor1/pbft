#include <iostream>
#include <string>
#include "config.h"
#include "pbft_server.h"

int main(int argc, char* argv[]) {
	if (argc != 3) {
		std::cerr << "Usage: " << argv[0] << " <node_id> <config_file>" << std::endl;
		return 1;
	}
	int node_id = std::stoi(argv[1]);
	std::string config_file = argv[2];

	ClusterConfig& config = ClusterConfig::GetInstance();
	if (!config.LoadConfig(config_file)) {
		std::cerr << "Failed to load configuration." << std::endl;
		return 1;
	}

	if (!config.LoadClientsConfig("clients.json")) {
		std::cerr << "Failed to load clients configuration." << std::endl;
		return 1;
	}

	config.SetNodeId(node_id);
	const NodeInfo* node_info = config.GetNodeInfo(node_id);
	if (!node_info) {
		std::cerr << "Node ID " << node_id << " not found in configuration." << std::endl;
		return 1;
	}

	std::cout << "Starting PBFT replica " << node_id << " on " << node_info->GetFullAddress() << "\n";

	int num_nodes = static_cast<int>(config.GetAllNodes().size());
	int f = (num_nodes - 1) / 3;

	PBFTServer server(*node_info, f, num_nodes);
	server.Run();
	return 0;
}
