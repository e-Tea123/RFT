//
// Created by Phillip Romig on 7/16/24.
//
#include <iostream>
#include <fstream>
#include <sys/socket.h>
#include <system_error>
#include <unistd.h>
#include <array>
#include <queue>
#include <sys/stat.h>

#include "timerC.h"
#include "unreliableTransport.h"
#include "logging.h"


#define WINDOW_SIZE 10
int main(int argc, char* argv[]) {

    // Defaults
    uint16_t portNum(12345);
    std::string hostname("");
    std::string inputFilename("");
    int requiredArgumentCount(0);


    int opt;
    try {
        while ((opt = getopt(argc, argv, "f:h:p:d:")) != -1) {
            switch (opt) {
                case 'p':
                    portNum = std::stoi(optarg);
                    break;
                case 'h':
                    hostname = optarg;
		    requiredArgumentCount++;
                    break;
                case 'd':
                    LOG_LEVEL = std::stoi(optarg);
                    break;
                case 'f':
                    inputFilename = optarg;
		    requiredArgumentCount++;
                    break;
                case '?':
                default:
                    std::cout << "Usage: " << argv[0] << " -f filename -h hostname [-p port] [-d debug_level]" << std::endl;
                    break;
            }
        }
    } catch (std::exception &e) {
        std::cout << "Usage: " << argv[0] << " -f filename -h hostname [-p port] [-d debug_level]" << std::endl;
        FATAL << "Invalid command line arguments: " << e.what() << ENDL;
        return(-1);
    }

    if (requiredArgumentCount != 2) {
        std::cout << "Usage: " << argv[0] << " -f filename -h hostname [-p port] [-d debug_level]" << std::endl;
	std::cerr << "hostname and filename are required." << std::endl;
	return(-1);
    }


    TRACE << "Command line arguments parsed." << ENDL;
    TRACE << "\tServername: " << hostname << ENDL;
    TRACE << "\tPort number: " << portNum << ENDL;
    TRACE << "\tDebug Level: " << LOG_LEVEL << ENDL;
    TRACE << "\tOutput file name: " << inputFilename << ENDL;

    // *********************************
    // * Open the input file
    // *********************************

    FILE* inputFile = fopen(inputFilename.c_str(), "r");

    try {

        // ***************************************************************
        // * Initialize your timer, window and the unreliableTransport etc.
        // **************************************************************
        auto* transport = new unreliableTransportC(hostname, portNum);
        auto* timer = new timerC;
        timer->setDuration(50); //set duration for 50ms
        std::queue<datagramS> windowPckts;

        // ***************************************************************
        // * Send the file one datagram at a time until they have all been
        // * acknowledged
        // **************************************************************
        bool allSent(false);
        bool allAcked(false);
        auto datagram = new datagramS;
        int seqNum = 1;
        int ackNum;
        int expectedFinalAck;
        int expectedFinalSeq;
        bool acked = false;

        //get file info
        struct stat file_stats;
        char filePath[100];
        sprintf(filePath, "%s", inputFilename.c_str());
        stat(filePath, &file_stats);
        if(file_stats.st_size <= 0){
            FATAL << "Input file size equal to 0" << ENDL;
            exit(-1);
        }
        expectedFinalAck = (file_stats.st_size / MAX_PAYLOAD_LENGTH) + 1;
        expectedFinalSeq = (file_stats.st_size / MAX_PAYLOAD_LENGTH) + 2;
        DEBUG << "DEBUG: File size: " << file_stats.st_size << ENDL;
        while ((!allSent) || (!allAcked)) {
	
		    //If there's space in the window, read some data from the file and send it.
            while(windowPckts.size()  < 10 && !allSent){
                //if file finished sending, transmit an empty packet and set allSent
                if(seqNum > expectedFinalSeq){  
                    DEBUG << "DEBUG: allSent TRUE" << ENDL;
                    allSent = true;
                    datagram->seqNum = seqNum;
                    datagram->checksum = computeChecksum(*datagram);
                    datagram->payloadLength = 0;;
                    transport->udt_send(*datagram);
                    break;
                }

                if(seqNum == 1) timer->start();     //set first packet timer

                int numBytesRead = fread(datagram->data, sizeof(char), MAX_PAYLOAD_LENGTH, inputFile);
                datagram->seqNum = seqNum;
                datagram->payloadLength = numBytesRead;
                datagram->checksum = computeChecksum(*datagram);
                transport->udt_send(*datagram);

                windowPckts.push(*datagram);
                seqNum++;
            }

            // Call udt_receive() to see if there is an acknowledgment.  If there is, process it.
            if (transport->udt_receive(*datagram) >= 0){
                ackNum = datagram->ackNum;
                if(ackNum >= expectedFinalAck){     //check for and set allAcked
                    DEBUG << "DEBUG: allAcked TRUE" << ENDL;
                    allAcked = true;
                }
                TRACE << "TRACE: Recieved packet, ACK NUM: " << ackNum << ENDL;
                
                //pop packets from the window that've been ACK'ed
                while(ackNum > windowPckts.front().seqNum){  
                    TRACE << "DEBUG: seqNum " << windowPckts.front().seqNum << "popped from window" << ENDL;
                    windowPckts.pop();
                    acked = true;
                }

                //set a new timer
                if(acked){
                    timer->start();
                    acked = false;
                }
            }
            
            // Check to see if the timer has expired.
            if(timer->timeout()){
                DEBUG << "DEBUG: TIMEOUT" << ENDL;
                std::queue<datagramS> queueCpy = windowPckts;

                //Resend all packets in window and restart timer
                while(!queueCpy.empty()){           
                    TRACE << "DEBUG: TIMEOUT, resent seqNum: " << queueCpy.front().seqNum << ENDL;
                    transport->udt_send(queueCpy.front());
                    queueCpy.pop();
                }
                timer->start();
            }
        }

        // cleanup and close the file and network.
        fclose(inputFile);
        delete datagram;

    } catch (std::exception &e) {
        FATAL<< "Error: " << e.what() << ENDL;
        exit(1);
    }
    return 0;
}
