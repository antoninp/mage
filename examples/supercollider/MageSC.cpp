 /* --------------------------------------------------------------------------------------------------- */
 /* 													*/
 /* 	This file is part of MAGE / pHTS( the performative HMM-based speech synthesis system )		*/
 /* 													*/
 /* 	MAGE / pHTS is free software: you can redistribute it and/or modify it under the terms		*/
 /* 	of the GNU General Public License as published by the Free Software Foundation, either		*/
 /* 	version 3 of the license, or any later version.							*/
 /* 													*/
 /* 	MAGE / pHTS is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY;	*/	
 /* 	without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.	*/
 /* 	See the GNU General Public License for more details.						*/
 /* 													*/	
 /* 	You should have received a copy of the GNU General Public License along with MAGE / pHTS.	*/ 
 /* 	If not, see http://www.gnu.org/licenses/							*/
 /* 													*/
 /* 													*/	
 /* 	Copyright 2011 University of Mons :								*/
 /* 													*/	
 /* 			Numediart Institute for New Media Art( www.numediart.org )			*/
 /* 			Acapela Group ( www.acapela-group.com )						*/
 /* 													*/
 /* 													*/
 /* 	 Developed by :											*/
 /* 													*/
 /* 		Maria Astrinaki, Alexis Moinet, Geoffrey Wilfart, Nicolas d'Alessandro, Thierry Dutoit	*/
 /* 													*/
 /* --------------------------------------------------------------------------------------------------- */

/* -----------------------------------------------------------------------------
 * 
 * This file implements a MAGE plug-in for SuperCollider.
 * 
 * Created by Antonin Puleo.
 * 
 * Copyright (c) 2014 University of Mons :
 *          
 *              Numediart Institute for New Media Art ( www.numediart.org )
 * 
 * A part of this code uses the Rasmus Dall's Incremental Speech Synthesizer
 * to generate labels from words.
 * 
 * -----------------------------------------------------------------------------
 */
#include "SC_PlugIn.h"

// Common includes :
#include <vector>
#include <map>
#include <queue>
#include <utility>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <pthread.h>
#include <string>

// Mage synthesizer include :
#include "mage.h"

// Rasmus text-to-label include :
#include "iss_txt.h"

// Namespaces :
using namespace std;
using namespace MAGE;

// InterfaceTable contains pointers to functions in the host (server).
static InterfaceTable *ft;

// declare struct to hold unit generator state
struct MageSC : public Unit
{
    // -- Mage :
    Mage * mage; //will need to create and destroy in NRT thread
    void * mageData;
    pthread_t thread;
    char labelPath[1024];
    vector < string > * labels;
    
    // -- Unit Internal :
    string * currentVoice;
    map < string, float > * voices;
    bool lexReady;
    
    // -- Rasmus ISS :
    // Text analysis module
    iss_txt * txt; //will need to create and destroy in NRT thread 
    void * txtData;
    
};

extern "C"
{
// -- Declare unit generator functions --
    
    // Ctor is called to initialize the unit generator.
    // It only executes once.
    void MageSC_Ctor(MageSC *unit);
    
    // Dtor is called to release the unit generator memory.
    void MageSC_Dtor(MageSC *unit);
    
    // The calculation function executes once per control period
    // which is typically 64 samples.
    void MageSC_next(MageSC *unit, int inNumSamples);
    
// -- Internal methods --
    
    // Open a file containing labels and store them in memory. 
    //Labels are not pushed into Mage yet !
    void fillLabels(MageSC *unit);
    
    // Push labels stored in memory into Mage.
    void loadLabels(MageSC *unit);
    
    // Main thread that runs Mage
    void * genThread(void * argv);
    
// -- OSC command functions --
    
    // Add a new predefined voice into Mage
    void addEngine(Unit *unit, struct sc_msg_iter *args);
    
    // Push directly a label given as argument into Mage (and also in memory)
    void pushLabel(Unit *unit, struct sc_msg_iter *args);
    
    // Re-push all the labels stored in memory into Mage. The argument indicates
    // the number of times all the labels have to be re-pushed.
    void reloadLabels(Unit *unit, struct sc_msg_iter *args);
    
    // Push directly a set of labels taken from a file into Mage (and store them
    // in memory). This erase the labels previously saved in memory.
    void loadLabelsFromFile(Unit *unit, struct sc_msg_iter *args);
    
    // Change the interpolation weight of the given voice.
    void voiceWeight(Unit *unit, struct sc_msg_iter *args);
    
    // Transcripts a string sentence passed as argument into a sequence of 
    // labels and directly pushes them into Mage.
    void text(Unit *unit, struct sc_msg_iter *args);
    
    // Load a dictionary from a file passed as argument.
    // This is needed to recognize syllables in a word and to generate 
    // corresponding labels.
    void loadDictionary(Unit *unit, struct sc_msg_iter *args);
}

//////////////////////////////////////////////////////////////////

// Ctor is called to initialize the unit generator.
// It only executes once.
void MageSC_Ctor(MageSC* unit)
{   
    // set the calculation function.
    SETCALC(MageSC_next);
    
    // initialize the unit generator state variables.
    unit->mage = NULL;
    unit->mageData = RTAlloc(unit->mWorld, sizeof(Mage));
    unit->mage = new (unit->mageData) Mage();
    
    unit->txt = NULL;
    unit->txtData = RTAlloc(unit->mWorld, sizeof(iss_txt));
    unit->txt = new (unit->txtData) iss_txt();
    
    unit->lexReady = false;
    
    //TODO: Is this the right way to do this ? How to do it with RTAlloc ?
    unit->labels = new vector < string >;
    unit->voices = new map < string, float >;
    unit->currentVoice = new string("");
    
    // start MAGE thread.
    pthread_create(&(unit->thread), NULL, genThread, (void *) unit);
    
    // Define OSC commands.
    DefineUnitCmd("MageSC", "pushLabel", pushLabel);
    DefineUnitCmd("MageSC", "addVoice", addEngine);
    DefineUnitCmd("MageSC", "reloadLabels", reloadLabels);
    DefineUnitCmd("MageSC", "loadLabelsFromFile", loadLabelsFromFile);
    DefineUnitCmd("MageSC", "voiceWeight", voiceWeight);
    DefineUnitCmd("MageSC", "text", text); 
    DefineUnitCmd("MageSC", "dictionary", loadDictionary);
    
    printf("Mage successfully started ! Now add a voice before pushing labels !\n");
}

// Dtor is called to release the unit generator memory.
void MageSC_Dtor(MageSC* unit)
{    
    // Stop mage thread
    pthread_cancel(unit->thread);
    pthread_join(unit->thread, NULL);
    printf("Mage Thread Stopped !\n");
    
    //TODO: Is this the right way to do this ? Must be done thanks to RTFree ?
    delete unit->labels;
    delete unit->voices;
    delete unit->currentVoice;
    
    // NRT desallocation :
    // explicitly call destructor ...
    unit->mage->~Mage();
    unit->txt->~iss_txt();
    // ... and free associated memory explicitly via SC mechanism
    RTFree(unit->mWorld, unit->mageData);
    RTFree(unit->mWorld, unit->txtData);
    
    printf("Mage successfully destroyed !\n");
}

//////////////////////////////////////////////////////////////////

// The calculation function executes once per control period
// which is typically 64 samples.

// calculation function for a control rate argument
void MageSC_next(MageSC *unit, int inNumSamples)
{
    Mage * mage = unit->mage;
    
    // set output channel
    float *out = OUT(0);
    
    // get parameters from input
    float pitch = IN0(0);
    int speed = (int) ((float) defaultFrameRate / (float) IN0(1));
    float alpha = IN0(2);

    // set to mage
    mage->setPitch(pitch, scale);
    mage->setSpeed(speed, overwrite);
    mage->setAlpha(alpha);
    
    // update output samples
    for( int i = 0 ; i < inNumSamples ; i++ )
    {
	// generate the samples from the computed parameters taking into account the user control
	mage->updateSamples();
	
	// get the generated samples and set to output
	out[i] = mage->popSamples();
    }
}

//////////////////////////////////////////////////////////////////

// the entry point is called by the host when the plug-in is loaded
PluginLoad(MageSC)
{
	// InterfaceTable *inTable implicitly given as argument to the load function
	ft = inTable; // store pointer to InterfaceTable

        // Define our unit
	DefineDtorUnit(MageSC);
}

//////////////////////////////////////////////////////////////////

// Main thread that runs Mage
void * genThread(void * argv)
{
    printf( "Mage Thread running ...\n" );

    MageSC * unit = ( MageSC * ) argv;

    while( 1 )
    { 
        pthread_testcancel();
	
        if( unit->mage->popLabel() ) 
        {
            // prepare the model
            unit->mage->prepareModel(); 

            // compute the corresponding durations taking into account the model 
            // and if set, the interpolation and/or duration functions set by the user
            unit->mage->computeDuration(); 

            // compute the corresponding parameters taking into account the model 
            // and if set, the interpolation and/or duration functions set by the user
            unit->mage->computeParameters();

            // optimize the generated parameters 
            unit->mage->optimizeParameters();

            usleep( 100 );
        }
        else
        {
            usleep( 100 );
        }			
    }

    return ( NULL );
}

// Open a file containing labels and store them in memory. Labels are not pushed
// into Mage yet !
void fillLabels(MageSC* unit)
{
    string line;
    string filename = string(unit->labelPath);

    ifstream myfile( filename.c_str() );

    unit->labels->clear();

    if( !myfile.is_open() )
    {
        Print( "could not open file %s",filename.c_str() );
        return;
    }

    while( getline( myfile, line ) )
    {
        unit->labels->push_back(line);
    }

    myfile.close();

    return;
}

// Push labels stored in memory into Mage.
void loadLabels( MageSC * unit )
{
    Mage * mage = unit->mage;
    Label label;
    vector < string >::const_iterator it;

    for( it = unit->labels->begin(); it < unit->labels->end(); it++ )
    {
	label.setQuery( ( * it ) );
	mage->pushLabel( label );
        printf("New label added : %s \n", it->c_str());
    }

    return;
}

//////////////////////////////////////////////////////////////////
// OSC Commands functions

// Add a new predefined voice into Mage
void addEngine(Unit *unit, struct sc_msg_iter *args)
{
    MageSC * mUnit = (MageSC*) unit;
    
    // get arguments given in the OSC packet
    const char* name = args->gets(NULL);
    const char* folder = args->gets(NULL);
    
    // do the process
    if (name && folder)
    {
        if ( mUnit->voices->find(name) == mUnit->voices->end() )
        {
            map < string, float >::iterator it;
            map < string, double * > interpolationFunctions;
            
            mUnit->mage->addEngine(name, folder);;
            if ( !mUnit->currentVoice->empty() )
            {
                mUnit->mage->enableInterpolation(true);
            }
            else
            {
                mUnit->mage->setDefaultEngine(name);
            }

            mUnit->currentVoice->assign(name); 
            
            // set other voices weight to 0.
            for( it =  mUnit->voices->begin(); it !=  mUnit->voices->end(); it++ )
            {
                double interpolationWeights[nOfStreams + 1];
                
                ( * it ).second = 0.0f;
                
                for( unsigned int i = 0; i < nOfStreams + 1; i++ ) 
                {
                    interpolationWeights[i] = (double) ( * it ).second;
                }

                interpolationFunctions.insert(make_pair(( * it ).first, interpolationWeights));
            }
            mUnit->mage->setInterpolationFunctions( interpolationFunctions );
            
            // by default set new voice's weight to 1.
            mUnit->voices->insert(make_pair(name, 1.0f));      
        }
        else
        {
            printf("Warning :: Voice engine already added ! It was not added again. name: %s, folder: %s \n", name, folder);
        }       
    }
    else
    {
	printf("Warning :: Name or Folder not set ! name: %s, folder: %s \n", name, folder);
    }
    return;
}

// Push directly a label given as argument into Mage (and also in memory)
void pushLabel(Unit *unit, struct sc_msg_iter *args)
{
    MageSC * mUnit = (MageSC*) unit;
    Label label;
    
    // get arguments given in the OSC packet
    const char* in = args->gets(NULL);
    
    // do the process
    if (in) 
    {
	if ( mUnit->currentVoice->empty() )
        {
            printf("Warning :: Mage is not ready !! Maybe no engine voice added ?\n");
            return;
        }
        
        label.setQuery(in);
	mUnit->labels->push_back(in);
	mUnit->mage->pushLabel(label);
	printf("New label added : %s \n", in);
    }
    else
    {
	printf("Warning :: Nothing in this label ! label: %s \n", in);
    }
    
    return;
}

// Re-push all the labels stored in memory into Mage. The argument indicates
// the number of times all the labels have to be re-pushed.
// TODO: save labels pushed before repushing them.
void reloadLabels(Unit *unit, struct sc_msg_iter *args)
{
    MageSC * mUnit = (MageSC*) unit;
    
    // get arguments given in the OSC packet
    float times = args->getf(0);
    
    // do the process
    if (times > 0) 
    {
	if ( mUnit->currentVoice->empty() )
        {
            printf("Warning :: Mage is not ready !! Maybe no engine voice added ?\n");
            return;
        }
        
        while( times-- )
	{
	    printf("Reloading labels to MAGE... %f \n", times);
	    loadLabels(mUnit);
	}
    }
    
    return;
}

// Push directly a set of labels taken from a file into Mage (and store them in
// memory). This erase the labels previously saved in memory.
void loadLabelsFromFile(Unit *unit, struct sc_msg_iter *args)
{
    MageSC * mUnit = (MageSC*) unit;
    
    // get arguments given in the OSC packet
    const char* folder = args->gets(NULL);
    
    // do the process
    if (folder) 
    {
	if ( mUnit->currentVoice->empty() )
        {
            printf("Warning :: Mage is not ready !! Maybe no engine voice added ?\n");
            return;
        }
        
        // fill list of Labels from file.
	strcpy(mUnit->labelPath, folder);
	fillLabels(mUnit);
	// load list of Labels into MAGE
	loadLabels(mUnit);
    }
    else
    {
	printf("Warning :: Folder not set ! folder: %s \n", folder);
    }
    
    return;
}

// Change the interpolation weight of the given voice.
void voiceWeight(Unit *unit, struct sc_msg_iter *args)
{
    MageSC * mUnit = (MageSC*) unit;
    
    // get arguments given in the OSC packet
    const char* voice = args->gets(NULL);
    float weight = args->getf(0);
    
    // do the process
    if (voice && weight >= 0) 
    {
        map < string, float >::iterator itVoices;
        itVoices = mUnit->voices->find(voice);
        
        if ( itVoices != mUnit->voices->end() )
        {
            double interpolationWeights[nOfStreams + 1];
            map < string, double * > interpolationFunctions;
            map < string, float >::iterator it;
            float total = 0.0f;
            
            // check if new weight + others exceed 1.0 and
            // change new weight to reach 1.0 if it's the case.
            for( it =  mUnit->voices->begin(); it !=  mUnit->voices->end(); it++ )
            {
                if ( it != itVoices )
                {
                    total += ( * it ).second;
                }
            }

            if ( (weight + total) > 1.0f)
            {
                weight = 1.0f - total;
                printf("Warning :: New weight too high ! Setting it to %f in order to reach 1.0.\n", weight);
            }
            
            // set the new weight
            ( * itVoices ).second = weight;

            for( unsigned int i = 0; i < nOfStreams + 1; i++ ) 
            {
                interpolationWeights[i] = (double) weight;
            }

            interpolationFunctions[voice] = interpolationWeights;

            mUnit->mage->setInterpolationFunctions( interpolationFunctions );
        }
        else
        {
            printf("Warning :: Voice not found ! voice: %s \n", voice);
        }
        	
    }
    else
    {
	printf("Warning :: Voice name or Weight incorrectly set ! voice: %s, weight: %f \n", voice, weight);
    }

    return;
}

// Transcripts a string sentence passed as argument into a sequence of labels 
// and directly pushes them into Mage.
void text(Unit *unit, struct sc_msg_iter *args)
{
    MageSC * mUnit = (MageSC*) unit;
    iss_txt * txt = mUnit->txt;
    
    // get arguments given in the OSC packet
    const char* text = args->gets(NULL);
    
    // do the process
    if(text)
    {
        // Is there a lexicon already ?
        if (mUnit->lexReady)
        {
            mUnit->labels->clear();
            istringstream strstrm(text);
            string word;
            bool go = false;
            while (getline(strstrm, word, ' '))
            {
                    txt->processWord(&word, &go);
                    word.clear();
            }
            queue <string> lablist = txt->getLabelList();
            while( !lablist.empty() )
            {
                    string q = lablist.front();
                    mUnit->labels->push_back( q );
                    lablist.pop();
                    txt->popLabel();
            }
            loadLabels(mUnit);
        }
        else
        {
            printf("Warning :: Please enter a dictionary first !\n");
        }
        
    }
    else
    {
	printf("Warning :: No text set ! text: %s\n", text);
    }
}

// Load a dictionary from a file passed as argument.
// This is needed to recognize syllables in a word and to generate 
// corresponding labels.
void loadDictionary(Unit *unit, struct sc_msg_iter *args)
{
    MageSC * mUnit = (MageSC*) unit;
    iss_txt * txt = mUnit->txt;
    
    // get arguments given in the OSC packet
    const char* path = args->gets(NULL);
    
    // do the process
    if(path)
    {
        //Load lexicon
        if(txt->setDictionary(path))
        {
            mUnit->lexReady = true;
            bool go = false;
            string word;
            //Add the first pauses to prep engine
            for (int i = 0; 4 > i; i++)
            {
                    word = ".";
                    txt->processWord(&word, &go);
            }
            printf("Dictionary successfully loaded ! Now, you can use the speak function !\n");
        }
        else
        {
            printf("Warning :: Something got wrong when loading this dictionary ! Nothing loaded. Please check the path: %s\n", path);
        }
    }
    else
    {
	printf("Warning :: No path set ! path: %s\n", path);
    }
}

///////////////////////////////////// EOF //////////////////////////////////////