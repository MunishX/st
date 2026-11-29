#!/bin/bash

#################################################################

# predefined variables
APP_NAME="Microsocks"
APP_NAME_SMALL="microsocks"
APP_Description="microsocks SOCKS5 server"
APP_Documentation="https://github.com/rofl0r/microsocks"
APP_SYSTEMD_RUN_AFTER="network.target auditd.service"

SET_APP_USER_GROUP="n"
APP_USER=""
APP_GROUP=""

############
SET_APP_DIR="n"
APP_DIR=""
APP_FOLDER=""
APP_START_FILE=""

SET_APP_LOG="n"
APP_LOG_FOLDER="logs"
#############

# use variables from enverinment file in APP_START_COMMAND
APP_START_COMMAND="/usr/bin/microsocks -1 -i ${MICROSOCKS_BIND_IP} -p ${MICROSOCKS_BIND_PORT} -u ${MICROSOCKS_LOGIN} -P ${MICROSOCKS_PASSW}"

##################################################################

#----------------------------------------------------------
# APP START
#----------------------------------------------------------

set -e

#----------------------------------------------------------
# Must be run as root
#----------------------------------------------------------
if [[ $EUID -ne 0 ]]; then
    echo "Error: Please run this installer using sudo or as root."
    exit 1
fi



echo
echo "Application Directory : $APP_DIR"
echo "Service Name          : $SERVICE_NAME"
echo





select_user_group(){
    if [ $SET_APP_USER_GROUP != "n" ]; then
    else
    return 0
    fi
    
    #----------------------------------------------------------
    # Detect default user
    #----------------------------------------------------------
    DEFAULT_USER="${SUDO_USER:-}"

    #----------------------------------------------------------
    # Ask for service user
    #----------------------------------------------------------
    while true; do
        if [[ -n "$DEFAULT_USER" ]]; then
            read -rp "Service User [$DEFAULT_USER]: " APP_USER
            APP_USER="${APP_USER:-$DEFAULT_USER}"
        else
            read -rp "Service User: " APP_USER
        fi
    
        if id "$APP_USER" >/dev/null 2>&1; then
            break
        fi
    
        echo "User '$APP_USER' does not exist."
    done
    
    #----------------------------------------------------------
    # Ask for service group
    #----------------------------------------------------------
    DEFAULT_GROUP="$APP_USER"
    
    while true; do
        read -rp "Service Group [$DEFAULT_GROUP]: " APP_GROUP
        APP_GROUP="${APP_GROUP:-$DEFAULT_GROUP}"
    
        if getent group "$APP_GROUP" >/dev/null; then
            break
        fi
    
        echo "Group '$APP_GROUP' does not exist."
    done
}

setup_app_dir(){
    if [ $SET_APP_DIR != "n" ]; then
    else
    return 0
    fi
    
    DEFAULT_APP_DIR="$(cd "$(dirname "$0")" && pwd)"
    DEFAULT_APP_FOLDER="$(basename "$DEFAULT_APP_DIR")"
    DEFAULT_APP_START_FILE="app.js"

    BASE_URL_OK=""
    while [[ $BASE_URL_OK = "" ]]; do # to be replaced with regex       
       read -p "(0/9) Using Base_URL '${BASE_URL}' (y/n) : " BASE_URL_OK
    done
    while true; do
        if [[ -n "$DEFAULT_USER" ]]; then
            read -rp "APP_NAME [$APP_NAME]: " APP_NAME
            APP_NAME="${APP_NAME:-$DEFAULT_USER}"
        else
            read -rp "Service User: " APP_USER
        fi
    
        if id "$APP_USER" >/dev/null 2>&1; then
            break
        fi
    
        echo "User '$APP_USER' does not exist."
    done
}

setup_app_log(){
    if [ "$SET_APP_DIR" != "n" ]; then
    else
    return 0
    fi
    
    if [ "$APP_DIR" == "" ]; then
        return 0
    else
        if [[ -e "$APP_DIR" ]]; then
            if [[ ! -d "$APP_DIR" ]]; then
                return 0
            fi
            
        else
            return 0
        fi
    fi
    
    #----------------------------------------------------------
    # Create logs Dir
    #----------------------------------------------------------
    #APP_LOG_FOLDER="logs"
    LOGS_DIR="$APP_DIR/$APP_LOG_FOLDER"
    
    if [[ -e "$LOGS_DIR" ]]; then
        if [[ ! -d "$LOGS_DIR" ]]; then
            echo "Error: '$LOGS_DIR' exists but is not a directory."
            exit 1
        fi
    else
        mkdir "$LOGS_DIR"
        if [ "$SET_APP_USER_GROUP" != "n" ]; then
            chown "$APP_USER:$APP_GROUP" "$LOGS_DIR"
        else
            chown root:root "$LOGS_DIR"
        fi
        chmod 755 "$LOGS_DIR"
    fi
}

detect_os(){
    os_type="NULL"

    if [ -n "$(command -v yum)" ]
    then
    os_type="yum"
    fi

    if [ -n "$(command -v apt-get)" ]
    then
    os_type="apt"
    fi

    if [[ $os_type = "NULL" ]]
    then
    echo "[error] Un-Supported OS found. Exiting.. Supported OS are: Ubuntu, Debian, CentOS, Rocky, AmlaLinux, Redhat and Fedora."
    exit 0
    else
    echo "[info] Supported OS found. OS_Type: $os_type"
    fi
}

install_prerequisite(){
    if [[ $os_type = "yum" ]]
    then
        sudo dnf groupinstall "Development Tools" -y
    fi

    if [[ $os_type = "apt" ]]
    then
        sudo apt update -y
        sudo apt install build-essential debhelper -y
    fi

    echo "[info] Prerequisite installed..."
}

install_microsocks(){
    cd /tmp
    rm -rf microsocks* && wget -O microsocks_source.zip https://github.com/rofl0r/microsocks/archive/refs/tags/v1.0.5.zip
    unzip microsocks_source.zip && cd microsocks*/
    make && sudo make install
    rm -rf microsocks* 

    echo "[info] Microsocks installed..."
}

detect_microsocks_bin_path(){
    if [ -e /usr/bin/microsocks ]
    then
    microsocks_bin_path="/usr/bin/microsocks"
    echo "[info] Microsocks bin_path: /usr/bin/microsocks "
    return 0
    fi
    
    if [ -e /usr/bin/microsocks ]
    then
    microsocks_bin_path="/usr/local/bin/microsocks"
    echo "[info] Microsocks bin_path: /usr/local/bin/microsocks "
    return 0
    fi

    echo "[error] microsocks_bin_path is found. Exiting..."
    exit 0
    
    #if [[ "$os_type" == "yum" ]]; then
    #    echo "[info] Installing basic tools via yum..."
    #    yum -y install nano wget curl net-tools lsof zip unzip sudo sed
    #    return 0
    #fi
    
}

install_service_file(){

#----------------------------------------------------------
# APP Service File Info
#----------------------------------------------------------
SERVICE_NAME="${APP_NAME_SMALL}.service"
SYSTEMD_DIR="/etc/systemd/system"

echo
echo "Installing service..."
echo

################ NEW #################
echo '' > /etc/${APP_NAME_SMALL}.conf

cat << EOF > "$SYSTEMD_DIR/$SERVICE_NAME"
[Unit]
Description=$APP_Description
Documentation=$APP_Documentation
After=$APP_SYSTEMD_RUN_AFTER

[Service]
Type=simple
EnvironmentFile=/etc/${APP_NAME_SMALL}.conf

#User=__APP_USER__
#Group=__APP_GROUP__

#Environment="APP_DIR=__APP_DIR__"
#Environment="APP_FOLDER=__APP_FOLDER__"

#WorkingDirectory=__APP_DIR__
ExecStart=$APP_START_COMMAND

#StandardOutput=file:__APP_DIR__/logs/output.txt
#StandardError=file:__APP_DIR__/logs/error.txt
##StandardOutput=append:__APP_DIR__/logs/output.txt
##StandardError=append:__APP_DIR__/logs/error.txt

Restart=always
RestartSec=10

[Install]
WantedBy=multi-user.target

EOF

#sed -i \
#    -e "s|__APP_DIR__|$APP_DIR|g" \
#    -e "s|__APP_FOLDER__|$APP_FOLDER|g" \
#    -e "s|__APP_USER__|$APP_USER|g" \
#    -e "s|__APP_GROUP__|$APP_GROUP|g" \
#    -e "s|____|$APP_START_COMMAND|g" \
#    "$SYSTEMD_DIR/$SERVICE_NAME"

chmod 644 "$SYSTEMD_DIR/$SERVICE_NAME"

##############################

systemctl daemon-reload
systemctl enable "$SERVICE_NAME"

}

install_finished(){
    echo
    echo "=========================================="
    echo "Installation completed successfully."
    echo "=========================================="
    echo
    echo "Service Name          : $SERVICE_NAME"
    echo "Service File          : $SYSTEMD_DIR$SERVICE_NAME"
    echo "User                  : $APP_USER"
    echo "Group                 : $APP_GROUP"
    echo "APP_START_COMMAND     : $APP_START_COMMAND"
    echo
    echo "Commands:"
    echo "  systemctl start $SERVICE_NAME"
    echo "  systemctl stop $SERVICE_NAME"
    echo "  systemctl restart $SERVICE_NAME"
    echo "  systemctl status $SERVICE_NAME"
    echo
}

detect_os

install_prerequisite
install_microsocks

select_user_group

setup_app_dir
setup_app_log

detect_microsocks_bin_path
install_service_file


install_finished


