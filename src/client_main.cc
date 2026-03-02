#include <iostream>
#include <string>
#include <thread>
#include <chrono>
#include "config.h"
#include "pbft_client.h"

void PrintUsage(const char* program_name) {
	std::cout << "Usage: " << program_name << " <client_id> <nodes_config> <clients_config>" << std::endl;
	std::cout << "Example: " << program_name << " clientA nodes.json clients.json" << std::endl;
}

void InteractiveMenu(PBFTClient& client, const std::string& client_id) {
	while (true) {
		std::cout << "\n=== PBFT Banking Client (" << client_id << ") ===" << std::endl;
		std::cout << "1. Check Balance (Read-Only)" << std::endl;
		std::cout << "2. Transfer Funds" << std::endl;
		std::cout << "3. Exit" << std::endl;
		std::cout << "Choose an option: ";
		
		int choice;
		std::cin >> choice;
		
		if (choice == 1) {
			std::cout << "\nSending read request..." << std::endl;
			bool success = client.SendReadRequest();
			if (success) {
				std::cout << "Read request completed successfully" << std::endl;
			} else {
				std::cout << "Read request failed or timed out" << std::endl;
			}
		}
		else if (choice == 2) {
			std::string recipient;
			int amount;
			
			std::cout << "Enter recipient client ID: ";
			std::cin >> recipient;
			std::cout << "Enter amount to transfer: ";
			std::cin >> amount;
			
			std::cout << "\nSending transfer request..." << std::endl;
			bool success = client.SendTransferRequest(recipient, amount);
			if (success) {
				std::cout << "Transfer completed successfully" << std::endl;
			} else {
				std::cout << "Transfer failed or timed out" << std::endl;
			}
		}
		else if (choice == 3) {
			std::cout << "Exiting..." << std::endl;
			break;
		}
		else {
			std::cout << "Invalid choice. Please try again." << std::endl;
		}
		
		std::this_thread::sleep_for(std::chrono::milliseconds(500));
	}
}

int main(int argc, char* argv[]) {
	if (argc != 4) {
		PrintUsage(argv[0]);
		return 1;
	}
	
	std::string client_id = argv[1];
	std::string nodes_config = argv[2];
	std::string clients_config = argv[3];
	
	// Load configurations
	ClusterConfig& config = ClusterConfig::GetInstance();
	if (!config.LoadConfig(nodes_config)) {
		std::cerr << "Failed to load nodes configuration." << std::endl;
		return 1;
	}
	
	if (!config.LoadClientsConfig(clients_config)) {
		std::cerr << "Failed to load clients configuration." << std::endl;
		return 1;
	}
	
	// Get client info
	const ClientInfo* client_info = config.GetClientInfo(client_id);
	if (!client_info) {
		std::cerr << "Client ID " << client_id << " not found in configuration." << std::endl;
		return 1;
	}
	
	// Calculate f and num_nodes
	int num_nodes = static_cast<int>(config.GetAllNodes().size());
	int f = (num_nodes - 1) / 3;
	
	std::cout << "Starting PBFT client " << client_id << std::endl;
	std::cout << "Number of nodes: " << num_nodes << ", f: " << f << std::endl;
	
	try {
		PBFTClient client(*client_info, f, num_nodes);
		
		// Run server in background thread to receive replies
		std::thread server_thread([&client]() {
			client.Run();
		});
		
		// Run interactive menu in main thread
		std::this_thread::sleep_for(std::chrono::seconds(1)); // Give server time to start
		InteractiveMenu(client, client_id);
		
		if (server_thread.joinable()) {
			server_thread.detach();
		}
	}
	catch (const std::exception& e) {
		std::cerr << "Error: " << e.what() << std::endl;
		return 1;
	}
	
	return 0;
}
