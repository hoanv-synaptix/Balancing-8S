/**
  ******************************************************************************
  * @file    ymodem.c
  * @brief   This file provides all the software functions related to the Ymodem 
  *          protocol.
  ******************************************************************************
  */

#include "ymodem.h"
#include "usart.h"
#include "bootloader.h"

#include <stdbool.h>

extern UART_HandleTypeDef huart2;
#define YMODEM_UART &huart2

/* Private functions */
static uint16_t UpdateCRC16(uint16_t crcIn, uint8_t byte)
{
    uint32_t crc = crcIn;
    uint32_t in = byte | 0x100;

    do
    {
        crc <<= 1;
        in <<= 1;
        if(in & 0x100)
            ++crc;
        if(crc & 0x10000)
            crc ^= 0x1021;
    }
    
    while(!(in & 0x10000));

    return crc & 0xffffu;
}

static uint16_t Cal_CRC16(const uint8_t* data, uint32_t size)
{
    uint32_t crc = 0;
    const uint8_t* dataEnd = data+size;

    while(data < dataEnd)
        crc = UpdateCRC16(crc, *data++);
 
    crc = UpdateCRC16(crc, 0);
    crc = UpdateCRC16(crc, 0);

    return crc&0xffffu;
}

static HAL_StatusTypeDef Receive_Byte(uint8_t *c, uint32_t timeout)
{
    return HAL_UART_Receive(YMODEM_UART, c, 1, timeout);
}

static uint32_t Receive_Packet(uint8_t *data, int *length, uint32_t timeout)
{
    uint16_t i, packet_size;
    uint8_t c;
    *length = 0;
    if (Receive_Byte(&c, timeout) != HAL_OK)
    {
        return 1;
    }
    
    switch (c)
    {
        case SOH:
            packet_size = PACKET_SIZE;
            break;
        case STX:
            packet_size = PACKET_1K_SIZE;
            break;
        case EOT:
            return 2;
        case CA:
            if ((Receive_Byte(&c, timeout) == HAL_OK) && (c == CA))
            {
                *length = -1;
                return 0;
            }
            else
            {
                return 1;
            }
        case ABORT1:
        case ABORT2:
            return 1;
        default:
            return 1;
    }
    
    *data = c;
    for (i = 1; i < (packet_size + PACKET_OVERHEAD); i++)
    {
        if (Receive_Byte(data + i, timeout) != HAL_OK)
        {
            return 1;
        }
    }
    
    if (data[PACKET_SEQNO_INDEX] != ((data[PACKET_SEQNO_COMP_INDEX] ^ 0xff) & 0xff))
    {
        return 1;
    }
    
    uint16_t crc = Cal_CRC16(&data[PACKET_HEADER], packet_size);
    if (crc != ((data[packet_size + PACKET_HEADER] << 8) | data[packet_size + PACKET_HEADER + 1]))
    {
        return 1;
    }
    
    *length = packet_size;
    return 0;
}

static void Send_Byte(uint8_t c)
{
    HAL_UART_Transmit(YMODEM_UART, &c, 1, 100);
}

static bool Parse_File_Size(const uint8_t *payload, int payload_size, uint32_t max_size, uint32_t *filesize)
{
    int index = 0;
    uint32_t value = 0u;
    uint32_t digits = 0u;

    while ((index < payload_size) && (payload[index] != 0u)) {
        index++;
    }

    if (index >= payload_size) {
        return false;
    }

    index++;

    while ((index < payload_size) && (payload[index] != 0u) && (payload[index] != (uint8_t)' ')) {
        uint8_t c = payload[index];
        if (c < (uint8_t)'0' || c > (uint8_t)'9') {
            return false;
        }

        uint32_t digit = (uint32_t)(c - (uint8_t)'0');
        if (value > ((UINT32_MAX - digit) / 10u)) {
            return false;
        }

        value = (value * 10u) + digit;
        digits++;
        index++;
    }

    if (digits == 0u || value == 0u || value > max_size) {
        return false;
    }

    *filesize = value;
    return true;
}

/**
  * @brief  Receive a file using the ymodem protocol.
  * @param  flash_destination: Address to write the file
  * @param  max_size: Maximum bytes allowed at flash_destination
  * @param  received_size: Number of image bytes received
  * @retval 0: Successfully received, -1: Error
  */
int32_t Ymodem_Receive(uint32_t flash_destination, uint32_t max_size, uint32_t *received_size)
{
    uint8_t packet_data[PACKET_1K_SIZE + PACKET_OVERHEAD];
    int packet_length, session_done = 0, file_done = 0;
    int errors = 0, session_begin = 0;
    uint32_t flashaddress = flash_destination;
    uint32_t filesize = 0;
    uint32_t bytes_written = 0;

    if (max_size == 0u || received_size == 0) {
        return -1;
    }

    *received_size = 0u;

    while ((session_done == 0) && (errors < MAX_ERRORS))
    {
        errors = 0;
        session_begin = 0;
        flashaddress = flash_destination;
        
        while ((file_done == 0) && (errors < MAX_ERRORS))
        {
            if (session_begin == 0) {
                Send_Byte(CRC16);
            }
            uint32_t res = Receive_Packet(packet_data, &packet_length, 1000);
            
            if (res == 0)
            {
                errors = 0;
                switch (packet_length)
                {
                    case -1:
                        Send_Byte(ACK);
                        return -1;
                    case 0:
                        break;
                    default:
                        if ((packet_data[PACKET_SEQNO_INDEX] & 0xff) != (session_begin & 0xff))
                        {
                            Send_Byte(NAK);
                        }
                        else
                        {
                            if (session_begin == 0)
                            {
                                if (packet_data[PACKET_HEADER] != 0)
                                {
                                    if (!Parse_File_Size(&packet_data[PACKET_HEADER], packet_length, max_size, &filesize))
                                    {
                                        Send_Byte(CA);
                                        Send_Byte(CA);
                                        return -1;
                                    }
                                    
                                    /* Erase Slot B before writing */
                                    if (flash_destination == SLOT_B_ADDRESS) {
                                        if (Bootloader_Erase_SlotB() != BL_OK) {
                                            Send_Byte(CA);
                                            Send_Byte(CA);
                                            return -1;
                                        }
                                    } else {
                                        if (Bootloader_Erase_SlotA() != BL_OK) {
                                            Send_Byte(CA);
                                            Send_Byte(CA);
                                            return -1;
                                        }
                                    }
                                    if (Bootloader_FlashBegin() != BL_OK) {
                                        Send_Byte(CA);
                                        Send_Byte(CA);
                                        return -1;
                                    }
                                    
                                    Send_Byte(ACK);
                                    Send_Byte(CRC16);
                                }
                                else
                                {
                                    Send_Byte(ACK);
                                    file_done = 1;
                                    session_done = 1;
                                    break;
                                }
                            }
                            else
                            {
                                if (bytes_written >= filesize)
                                {
                                    Send_Byte(ACK);
                                }
                                else
                                {
                                    uint32_t packet_remaining = filesize - bytes_written;
                                    if (packet_remaining > (uint32_t)packet_length) {
                                        packet_remaining = (uint32_t)packet_length;
                                    }

                                    for (uint32_t j = 0u; j < packet_remaining; j += 8u)
                                    {
                                        uint64_t dword = 0xFFFFFFFFFFFFFFFFull;
                                        uint32_t chunk = ((packet_remaining - j) >= 8u) ? 8u : (packet_remaining - j);

                                        for (uint32_t k = 0u; k < chunk; k++) {
                                            dword &= ~((uint64_t)0xFFu << (k * 8u));
                                            dword |= ((uint64_t)packet_data[PACKET_HEADER + j + k] << (k * 8u));
                                        }

                                        if (Bootloader_FlashNext(flashaddress, dword) != BL_OK) {
                                            Bootloader_FlashEnd();
                                            Send_Byte(CA);
                                            Send_Byte(CA);
                                            return -1;
                                        }

                                        flashaddress += 8u;
                                    }

                                    bytes_written += packet_remaining;
                                    Send_Byte(ACK);
                                }
                            }
                            session_begin++;
                        }
                }
            }
            else if (res == 2)
            {
                Send_Byte(ACK);
                file_done = 1;
                session_begin = 0;
                Bootloader_FlashEnd();
                if (bytes_written != filesize) {
                    return -1;
                }
                *received_size = bytes_written;
                session_done = 1;
            }
            else
            {
                errors++;
            }
        }
    }
    return (errors >= MAX_ERRORS) ? -1 : 0;
}
