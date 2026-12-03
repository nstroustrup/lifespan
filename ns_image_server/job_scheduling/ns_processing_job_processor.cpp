#include "ns_processing_job_processor.h"
#include "ns_processing_job_push_scheduler.h"
#include "ns_captured_image_statistics_set.h"
#include <map>
#include <vector>
#include "ns_image_server.h"
#ifndef NS_ONLY_IMAGE_ACQUISITION
#include "ns_experiment_storyboard.h"
#include "ns_time_path_image_analyzer.h"
#include "ns_hidden_markov_model_posture_analyzer.h"
#include "ns_hand_annotation_loader.h"
#include "ns_heat_map_interpolation.h"
#include "ns_image_server_time_path_inferred_worm_aggregator.h"
#include "ns_analyze_movement_over_time.h"
#endif
#include "ns_processing_job_scheduler.h"

using namespace std;
ns_processing_job_processor * ns_processing_job_processor_factory::generate(const ns_processing_job & job, ns_image_server & image_server, ns_image_processing_pipeline * pipeline){

	if (!job.has_a_valid_job_type())
		throw ns_ex("ns_processing_job_scheduler::run_job_from_push_queue()::Unknown job type found in queue.");
	#ifndef NS_ONLY_IMAGE_ACQUISITION
	if (job.is_job_type(ns_processing_job::ns_sample_job) && !job.is_job_type(ns_processing_job::ns_image_job)){
		if (pipeline == 0)
			return new ns_processing_job_sample_processor(job,image_server);
		else 	return new ns_processing_job_sample_processor(job,image_server,pipeline);
	}

	if (job.is_job_type(ns_processing_job::ns_movement_job) && job.movement_record_id != 0){
		throw ns_ex("Depreciated!");
		//	if (image_server==0)
		//			return new ns_processing_job_movement_processor(job);
		//	else	return new ns_processing_job_movement_processor(job,*image_server,pipeline);
	}

	if (job.is_job_type(ns_processing_job::ns_region_job)){
		if (pipeline == 0)
			return new ns_processing_job_region_processor(job,image_server);
			else 	return new ns_processing_job_region_processor(job,image_server,pipeline);
	}

	if (job.is_job_type(ns_processing_job::ns_whole_region_job)){
		if (pipeline == 0)
			return new ns_processing_job_whole_region_processor(job,image_server);
			else 	return new ns_processing_job_whole_region_processor(job,image_server,pipeline);
	}

	if (job.is_job_type(ns_processing_job::ns_whole_sample_job)){
		if (pipeline == 0)
			return new ns_processing_job_whole_sample_processor(job,image_server);
			else 	return new ns_processing_job_whole_sample_processor(job,image_server,pipeline);
	}
#endif
	if (job.is_job_type(ns_processing_job::ns_maintenance_job)){
		if (pipeline == 0)
			return new ns_processing_job_maintenance_processor(job,image_server);
			else 	return new ns_processing_job_maintenance_processor(job,image_server,pipeline);
	}
#ifndef NS_ONLY_IMAGE_ACQUISITION
	if (job.is_job_type(ns_processing_job::ns_image_job)){
		if (pipeline == 0)
			return new ns_processing_job_image_processor(job,image_server);
			else 	return new ns_processing_job_image_processor(job,image_server,pipeline);
	}

	if (job.is_job_type(ns_processing_job::ns_whole_experiment_job) ||
		job.is_job_type(ns_processing_job::ns_experiment_job))
			throw ns_ex("ns_processing_job_processor_factory::generate()::Whole experiment and experiment jobs not implemented.");
#endif
	throw ns_ex("ns_processing_job_processor_factory::generate()::Unknown job type requested");
}


ns_image_server_captured_image_region ns_get_region_image(const ns_processing_job &job){
	ns_image_server_captured_image_region region_image;
	region_image.sample_id					= job.sample_id;
	region_image.experiment_id				= job.experiment_id;
	region_image.sample_name				= job.sample_name;
	region_image.experiment_name			= job.experiment_name;
	region_image.region_images_id			= job.sample_region_image_id;
	region_image.region_info_id				= job.region_id;
	region_image.region_name				= job.region_name;
	return region_image;
}
#ifndef NS_ONLY_IMAGE_ACQUISITION
bool ns_processing_job_sample_processor::job_is_still_relevant(ns_sql & sql, std::string & reason_not_relevant){
	sql << "SELECT image_id,small_image_id,mask_applied,currently_being_processed, problem FROM captured_images WHERE id=" << job.captured_image_id;
	ns_sql_result res;
	sql.get_rows(res);
	if (res.size() == 0)
		return false;
	//don't process jobs with no source image
	if (ns_atoi64(res[0][0].c_str()) == 0){
		reason_not_relevant = "Raw captured image does not exist.";
		return false;
	}
	//don't process completed jobs
	if (job.operations[ns_process_thumbnail] && ns_atoi64(res[0][1].c_str())!=0){
		reason_not_relevant = "Captured image's resized copy has already been calculated.";
		return false;
	}
	//don't process completed jobs
	if (job.operations[ns_process_apply_mask] && ns_atoi64(res[0][2].c_str())!=0){
		reason_not_relevant = "Captured image has already had its mask applied.";
		return false;
	}
	//don't processes busy or problem jobs
	ns_64_bit host_id = ns_atoi64(res[0][3].c_str());

	if (host_id != 0){
		reason_not_relevant = "Captured image is flagged as being processed by";
		reason_not_relevant += ns_to_string(host_id);
		return false;
	}
	if (ns_atoi64(res[0][4].c_str()) !=0){
		reason_not_relevant = "Captured image is flagged as having a problem";
		return false;
	}
	return true;
}

void ns_processing_job_sample_processor::handle_concequences_of_job_completion(const bool job_is_paused, ns_sql & sql){
	if (output_regions.size()){
		ns_image_server_push_job_scheduler push_scheduler;
		push_scheduler.report_sample_region_image(job_is_paused,output_regions,sql);
	}
}

void ns_processing_job_sample_processor::mark_subject_as_busy(const bool busy,ns_sql & sql){
	sql << "UPDATE captured_images SET currently_being_processed=" << busy_str(busy) << " WHERE id=" << job.captured_image_id;
	sql.send_query();
}
void ns_processing_job_sample_processor::mark_subject_as_problem(ns_64_bit problem_id,ns_sql & sql){
	ns_image_server_captured_image im;
	im.load_from_db(job.captured_image_id,&sql);
	im.mark_as_problem(&sql,problem_id);
	//sql.send_query();
}

void ns_processing_job_region_processor::handle_concequences_of_job_completion(const bool job_is_paused, ns_sql & sql){
	//only needed for old movement jobs
	//ns_image_server_push_job_scheduler push_scheduler;
	//ns_image_server_captured_image_region region_image(ns_get_region_image(job));
	//push_scheduler.report_sample_region_image(job_is_paused, std::vector<ns_image_server_captured_image_region>(1,region_image),sql,job.id,ns_processing_job::ns_region_job);
}
void ns_processing_job_region_processor::mark_subject_as_problem(const ns_64_bit problem_id,ns_sql & sql){
	ns_image_server_captured_image_region reg;
//	reg.load_from_db(job.region_id,&sql);
//	reg.mark_as_problem(&sql,problem_id);
}

bool ns_processing_job_region_processor::job_is_still_relevant(ns_sql & sql, std::string & reason_not_relevant){
	ns_image_server_captured_image_region reg;
	reg.load_from_db(job.sample_region_image_id,&sql);
	if (reg.problem_id != 0){
		reason_not_relevant = "The region image is flagged as having a problem.";
		return false;
	}
	if (reg.processor_id != 0){
		reason_not_relevant = "The region image is flagged as being processed by";
		reason_not_relevant += ns_to_string(reg.processor_id);
		return false;
	}
	for (unsigned int i = 0; i < job.operations.size(); i++){
		if (job.operations[i] && !reg.op_images_[i])
			return true;
	}
	reason_not_relevant = "For this region image, all requested operations have already been calculated";
	return false;
}
void ns_processing_job_region_processor::mark_subject_as_busy(const bool busy,ns_sql & sql){
	ns_image_server_captured_image_region reg;
	reg.load_from_db(job.sample_region_image_id,&sql);
	if (busy)
		reg.mark_as_under_processing(image_server->host_id(),&sql);
	else reg.mark_as_finished_processing(&sql);
}

bool ns_processing_job_whole_region_processor::job_is_still_relevant(ns_sql & sql, std::string & reason_not_relevant){
	return true;
}
void ns_processing_job_whole_region_processor::mark_subject_as_busy(const bool busy,ns_sql & sql){
	ns_64_bit s = 0;
	if (busy) s = image_server->host_id();
	sql << "UPDATE processing_jobs SET currently_under_processing = " << s << " WHERE id = " << job.id;
	sql.send_query();
	return;
}
void ns_processing_job_whole_region_processor::mark_subject_as_problem(const ns_64_bit problem_id,ns_sql & sql){
	return;
}

bool ns_processing_job_whole_sample_processor::job_is_still_relevant(ns_sql & sql, std::string & reason_not_relevant){
	return true;
}
void ns_processing_job_whole_sample_processor::mark_subject_as_busy(const bool busy,ns_sql & sql){
	return;
}
void ns_processing_job_whole_sample_processor::mark_subject_as_problem(const ns_64_bit problem_id,ns_sql & sql){
	return;
}
#endif
bool ns_processing_job_maintenance_processor::job_is_still_relevant(ns_sql & sql, std::string & reason_not_relevant){
	return true;
}
void ns_processing_job_maintenance_processor::mark_subject_as_busy(const bool busy,ns_sql & sql){
	ns_64_bit s = 0;
	if (busy) s = image_server->host_id();
	sql << "UPDATE processing_jobs SET currently_under_processing = " << s << " WHERE id = " << job.id;
	sql.send_query();
	return;
}
void ns_processing_job_maintenance_processor::mark_subject_as_problem(const ns_64_bit problem_id,ns_sql & sql){
	sql << "UPDATE processing_jobs SET problem = " << problem_id << " WHERE id = " << job.id;
	sql.send_query();
	return;
}


#ifndef NS_ONLY_IMAGE_ACQUISITION
bool ns_processing_job_image_processor::job_is_still_relevant(ns_sql & sql, std::string & reason_not_relevant){
	return true;
}
void ns_processing_job_image_processor::mark_subject_as_busy(const bool busy,ns_sql & sql){
	return;
}
void ns_processing_job_image_processor::mark_subject_as_problem(const ns_64_bit problem_id,ns_sql & sql){
	return;
}
bool ns_processing_job_sample_processor::identify_subjects_of_job_specification(std::vector<ns_processing_job_queue_item> & subjects,ns_sql & sql){
	if (job.operations[ns_process_apply_mask] != 0){
		//check to see that the region has a mask
		sql << "SELECT mask_id FROM capture_samples WHERE id = " << job.sample_id;
		ns_sql_result res;
		sql.get_rows(res);
		if(res.size()==0)
			throw ns_ex("ns_image_server_push_job_scheduler::report_new_job()::Cannot find sample id ") << job.sample_id << " in db.";
		if (ns_atoi64(res[0][0].c_str()) != 0){
			sql << "SELECT id FROM captured_images WHERE sample_id = " << job.sample_id << " AND mask_applied = 0 AND image_id != 0 AND problem = 0 AND censored = 0 AND currently_being_processed=0";
			sql.get_rows(res);
			for (unsigned int i = 0; i < res.size(); i++){
				ns_processing_job_queue_item item;
				item.captured_images_id = ns_atoi64(res[i][0].c_str());
				item.capture_sample_id = job.sample_id;
				item.job_id = job.id;
				if (job.is_a_multithreaded_job())
					item.job_class = 2;
				if (job.urgent) item.priority = ns_image_server_push_job_scheduler::ns_job_queue_urgent_priority;
				else item.priority = ns_image_server_push_job_scheduler::ns_job_queue_capture_sample_priority;
				subjects.push_back(item);
			}
		}
		return true;
	}
	if (job.operations[ns_process_thumbnail] != 0){
		sql << "SELECT id FROM captured_images WHERE sample_id = " << job.sample_id << " AND image_id != 0 AND small_image_id = 0 AND problem = 0 AND currently_being_processed=0";
		ns_sql_result res;
		sql.get_rows(res);
		for (unsigned int i = 0; i < res.size(); i++){
			ns_processing_job_queue_item item;
			item.captured_images_id = ns_atoi64(res[i][0].c_str());
			item.capture_sample_id = job.sample_id;
			item.job_id = job.id;
			if (job.is_a_multithreaded_job())
				item.job_class = 2;
			if (job.urgent) item.priority = ns_image_server_push_job_scheduler::ns_job_queue_urgent_priority;
			else item.priority = ns_image_server_push_job_scheduler::ns_job_queue_capture_sample_priority;
			subjects.push_back(item);
		}
		return true;
	}
	return false;
}

bool ns_processing_job_region_processor::identify_subjects_of_job_specification(std::vector<ns_processing_job_queue_item> & subjects, ns_sql & sql) {
	sql << "SELECT id FROM sample_region_images WHERE region_info_id=" << job.region_id << " AND problem =0 AND censored = 0 AND currently_under_processing=0";
	bool found_one(false);
	bool requested_constraint(false);
	for (unsigned int i = 1; i < (int)ns_process_last_task_marker; i++) {
		if (i == ns_process_analyze_mask || i == ns_process_compile_video ||
			i == ns_process_movement_coloring || i == ns_process_movement_mapping ||
			i == ns_process_posture_vis || i == ns_process_region_vis) continue;
		if (job.operations[i] == 1) {
			if (!found_one) {
				sql << " AND (";
				found_one = true;
			}
			if (requested_constraint) sql << "OR ";
			else requested_constraint = true;
			if (i == (unsigned int)ns_process_movement_coloring_with_graph || i == (unsigned int)ns_process_movement_coloring_with_survival)
				sql << " (sample_region_images.op" << i << "_image_id=0 AND sample_region_images.op" << ns_process_movement_coloring << "_image_id != 0) ";
			else
				sql << " sample_region_images.op" << i << "_image_id=0 ";
		}
	}
	if (found_one)
		sql << ")";
	ns_sql_result res;
	sql.get_rows(res);
//	ns_sql_full_table_lock lock(sql,"processing_job_queue");
	for (unsigned int i = 0; i < res.size(); i++){
		ns_processing_job_queue_item item;
		item.sample_region_info_id = job.region_id;
		item.sample_region_image_id = ns_atoi64(res[i][0].c_str());
		item.job_id = job.id;
		if (job.is_a_multithreaded_job())
			item.job_class = 2;
		if (job.urgent) item.priority = ns_image_server_push_job_scheduler::ns_job_queue_urgent_priority;
		else item.priority = ns_image_server_push_job_scheduler::ns_job_queue_region_priority;
		subjects.push_back(item);
	}
	//XXX lock.unlock();
	return true;
}

bool ns_processing_job_whole_region_processor::identify_subjects_of_job_specification(std::vector<ns_processing_job_queue_item> & subjects,ns_sql & sql){
	//we check to see if there is at least one frame existing in the region
	sql << "SELECT id FROM sample_region_images WHERE region_info_id=" << job.region_id << " LIMIT 1";
	ns_sql_result res;
	sql.get_rows(res);
	if (res.size() == 0)
		throw ns_ex("No sample region images exist for the specified whole region job.");

	//ns_sql_full_table_lock lock(sql,"processing_job_queue");
	ns_processing_job_queue_item item;
	item.sample_region_info_id = job.region_id;
	item.sample_region_image_id = ns_atoi64(res[0][0].c_str());
	item.job_id = job.id;
	if (job.operations[(int)ns_process_compile_video] != 0)
		item.job_class = 1;
	else if (job.is_a_multithreaded_job())
		item.job_class = 2;
	if (job.urgent) item.priority = ns_image_server_push_job_scheduler::ns_job_queue_urgent_priority;
	else item.priority = ns_image_server_push_job_scheduler::ns_job_queue_whole_region_priority;
	subjects.push_back(item);
	return true;

}
bool ns_processing_job_whole_sample_processor::identify_subjects_of_job_specification(std::vector<ns_processing_job_queue_item> & subjects,ns_sql & sql){
	sql << "SELECT id FROM captured_images WHERE sample_id=" << job.sample_id << " LIMIT 1";
	ns_sql_result res;
	sql.get_rows(res);
	if (res.size() == 0)
		throw ns_ex("No captured images exist for the specified whole region job.");

	ns_processing_job_queue_item item;
	item.capture_sample_id = job.sample_id;
	item.captured_images_id = ns_atoi64(res[0][0].c_str());
	item.job_id = job.id;
	if (job.operations[(int)ns_process_compile_video] != 0)
		item.job_class = 1; //only process one video per computer (because the code uses all processors effectively)
	else if (job.is_a_multithreaded_job())
		item.job_class = 2;
	if (job.urgent) item.priority = ns_image_server_push_job_scheduler::ns_job_queue_urgent_priority;
	else item.priority = ns_image_server_push_job_scheduler::ns_job_queue_whole_region_priority;
	subjects.push_back(item);
	return true;
}
#endif
bool ns_processing_job_maintenance_processor::identify_subjects_of_job_specification(std::vector<ns_processing_job_queue_item> & subjects,ns_sql & sql){
	ns_processing_job_queue_item item;
	item.experiment_id = job.experiment_id;
	item.capture_sample_id = job.sample_id;
	item.sample_region_info_id = job.region_id;
	item.job_id = job.id;
	if (job.urgent) item.priority = ns_image_server_push_job_scheduler::ns_job_queue_urgent_priority;
	else if (job.maintenance_task == ns_maintenance_compress_stored_images)
		item.priority = ns_image_server_push_job_scheduler::ns_job_queue_background_priority;
	else item.priority = ns_image_server_push_job_scheduler::ns_job_queue_maintenance_priority;
	if (job.is_a_multithreaded_job())
			item.job_class = 2;
	subjects.push_back(item);
	return true;
}

#ifndef NS_ONLY_IMAGE_ACQUISITION
bool ns_processing_job_image_processor::identify_subjects_of_job_specification(std::vector<ns_processing_job_queue_item> & subjects,ns_sql & sql){
	if (job.operations[ns_process_analyze_mask] == 0)
			throw ns_ex("ns_image_server_push_job::report_new_job::(Whole) Experiment and image jobs are not supported.");

	ns_processing_job_queue_item item;
	item.job_id = job.id;
	item.image_id = job.image_id;
	if (job.is_a_multithreaded_job())
		item.job_class = 2;
	if (job.urgent) item.priority = ns_image_server_push_job_scheduler::ns_job_queue_urgent_priority;
	else item.priority = ns_image_server_push_job_scheduler::ns_job_queue_image_priority;
	subjects.push_back(item);
	return true;

}

ns_64_bit ns_processing_job_sample_processor::run_job(ns_sql & sql){
	ns_image_server_captured_image sample;
	sample.captured_images_id		= job.captured_image_id;
	sample.sample_id				= job.sample_id;
	sample.experiment_id			= job.experiment_id;
	sample.sample_name				= job.sample_name;
	sample.experiment_name			= job.experiment_name;
	try {
		//if we're doing anything other than applying the mask, we can't handle it
		if (!job.operations[ns_process_apply_mask] && !job.operations[ns_process_thumbnail])
			throw ns_ex("ns_processing_job_scheduler::run_job_from_push_queue()::Operations other than masks and resize cannot currently be applied to samples");

		/*get_model(job,sql);
		if (job.model == 0)
			throw ns_ex("ns_processing_job_scheduler::run_job_from_push_queue()::Attempting to run task on region without specifying model");
		*/
		if (job.operations[ns_process_apply_mask]) {
			pipeline->apply_mask(sample, output_regions, sql);
		}
		else if (job.operations[ns_process_thumbnail]) {
			pipeline->resize_sample_image(sample, sql);
		}
	}
	catch (ns_ex & ex) {
		if (ex.type() == ns_do_not_flag_images_as_problem) {
			image_server_const.register_server_event(ex, &sql);
			return 0;
		}
		return image_server_const.register_server_event(ex, &sql);
	}
	return 0;
}
/*
bool ns_processing_job_movement_processor::run_job(ns_sql & sql){
	ns_worm_movement_measurement_set movement_record;
	movement_record.id = job.movement_record_id;
	pipeline->characterize_movement(movement_record, job.operations, sql);
	return true;
}*/

ns_64_bit ns_processing_job_region_processor::run_job(ns_sql & sql){
	try {
		ns_image_server_captured_image_region region_image(ns_get_region_image(job));

		if (job.operations[ns_process_thumbnail])
			pipeline->resize_region_image(region_image, sql);
		
		pipeline->process_region(region_image, job.operations, sql);
	}
	catch (ns_ex & ex) {
		return image_server_const.register_server_event(ex, &sql);
	}
	return 0;
}

ns_64_bit ns_processing_job_whole_region_processor::run_job(ns_sql & sql) {
	try {
		ns_image_server_captured_image_region region_image;
		region_image.sample_id = job.sample_id;
		region_image.experiment_id = job.experiment_id;
		region_image.sample_name = job.sample_name;
		region_image.experiment_name = job.experiment_name;
		region_image.region_info_id = job.region_id;
		region_image.region_images_id = job.sample_region_image_id;
		region_image.region_name = job.region_name;
		if (!image_server->compile_videos() && job.operations[(int)ns_process_compile_video])
			image_server->register_server_event(ns_image_server_event("Video job accepted by a node that cannot compile videos."), &sql);

		if (job.operations[(int)ns_process_compile_video]) {
			image_server->register_server_event(
				ns_image_server_event("Compiling Video for '")
				<< ns_processing_task_to_string(ns_process_compile_video) << "' on"
				<< job.experiment_name << "(" << job.experiment_id << ")" << job.sample_name << "(" << job.sample_id << ")"
				<< job.region_name << "(" << job.region_id << ")", &sql
			);
			sql << "SELECT time_at_which_animals_had_zero_age,time_of_last_valid_sample FROM sample_region_image_info WHERE id = " << job.region_id;
			ns_sql_result res;
			sql.get_rows(res);
			if (res.size() == 0)
				throw ns_ex("Could not load region");
			const unsigned long zero_time(atol(res[0][0].c_str()));
			const unsigned long default_stop_time(atol(res[0][1].c_str()));
#if !defined(NS_NO_XVID) && !defined(NS_ONLY_IMAGE_ANALYSIS)
			if (job.subregion_stop_time == 0)
				job.subregion_stop_time = default_stop_time;

			pipeline->compile_video(region_image, job.operations,
				ns_video_region_specification(job.subregion_position.x,
					job.subregion_position.y,
					job.subregion_size.x,
					job.subregion_size.y,
					job.subregion_start_time,
					job.subregion_stop_time,
					(ns_video_region_specification::ns_timestamp_type)((int)job.video_timestamp_type),
					zero_time,
					job.generate_video_at_high_res),
				sql);
#else
			throw ns_ex("The NS_NO_XVID flag was set, so xvid support has been disabled");
#endif
		}
		else if (job.operations[(int)ns_process_heat_map] || job.operations[(int)ns_process_static_mask]) {
			image_server->register_server_event(
				ns_image_server_event("Processing '")
				<< ((job.operations[(int)ns_process_heat_map]) ? ns_processing_task_to_string(ns_process_heat_map) : "") << " "
				<< ((job.operations[(int)ns_process_static_mask]) ? ns_processing_task_to_string(ns_process_static_mask) : "") << " on "
				<< job.experiment_name << "(" << job.experiment_id << ")" << job.sample_name << "(" << job.sample_id << ")"
				<< job.region_name << "(" << job.region_id << ")", &sql
			);
			pipeline->calculate_static_mask_and_heat_map(job.operations, region_image, sql);
		}
		else if (job.operations[(int)ns_process_subregion_label_mask])
			throw ns_ex("Subregion label masks cannot be processed in this way!");
		else throw ns_ex("ns_processing_job_scheduler::run_job_from_push_queue()::Unknown whole region job type.");
	}
	catch (ns_ex & ex) {
		return image_server_const.register_server_event(ex, &sql);
	}
	return 0;
}

ns_64_bit ns_processing_job_whole_sample_processor::run_job(ns_sql & sql) {
	try {
		ns_image_server_captured_image sample_image;
		sample_image.sample_id = job.sample_id;
		sample_image.experiment_id = job.experiment_id;
		sample_image.sample_name = job.sample_name;
		sample_image.experiment_name = job.experiment_name;
		sample_image.captured_images_id = job.captured_image_id;
		if (!image_server->compile_videos() && job.operations[(int)ns_process_compile_video]) {
			image_server->register_server_event(ns_image_server_event("Video job accepted by a node that cannot compile videos."), &sql);
		}

		if (job.operations[(int)ns_process_compile_video]) {
			sql << "SELECT MIN(capture_time) FROM captured_images WHERE sample_id = " << job.sample_id;
			ns_sql_result res;
			sql.get_rows(res);
			if (res.size() == 0)
				throw ns_ex("Sample has no images!");
			const unsigned long zero_time(atol(res[0][0].c_str()));
#if !defined(NS_NO_XVID) && !defined(NS_ONLY_IMAGE_ANALYSIS)
			pipeline->compile_video(sample_image, job.operations,
				ns_video_region_specification(job.subregion_position.x,
					job.subregion_position.y,
					job.subregion_size.x,
					job.subregion_size.y,
					job.subregion_start_time,
					job.subregion_stop_time,
					(ns_video_region_specification::ns_timestamp_type)((int)job.video_timestamp_type),
					zero_time,
					job.generate_video_at_high_res),

#else

			throw ns_ex("The NS_NO_XVID flag was set, so xvid support has been disabled");
#endif
			sql);
		}

		else if (job.operations[(int)ns_process_heat_map] || job.operations[(int)ns_process_static_mask] || job.operations[(int)ns_process_subregion_label_mask])
			throw ns_ex("Cannot calculate heat map or subregion label mask for an entire sample");
		else throw ns_ex("Unknown whole region job type");
	}
	catch (ns_ex & ex) {
		return image_server_const.register_server_event(ex, &sql);
	}
	return 0;
}

#endif

void ns_processing_job_maintenance_processor::delete_job(ns_sql & sql){
	if (!delete_job_){
		sql << "UPDATE processing_jobs SET currently_under_processing=0 WHERE id=" << job.id;
		sql.send_query();
		if (parent_job.id != 0){
			sql << "UPDATE processing_jobs SET currently_under_processing=0 WHERE id=" << parent_job.id;
			sql.send_query();
		}
		return;
	}
	//delete the job from the queue.
	sql << "DELETE from processing_jobs WHERE id=" << job.id;
	sql.send_query();
	if (parent_job.id != 0){
		sql << "DELETE from processing_jobs WHERE id=" << parent_job.id;
		sql.send_query();
	}
}
#ifndef NS_ONLY_IMAGE_ACQUISITION
void ns_storyboard_spec_from_job(const ns_processing_job & job, std::vector<ns_experiment_storyboard_spec> & specs){
	specs.resize(0);
	ns_experiment_storyboard_spec spec;
	if (job.region_id != 0)
		spec.region_id = job.region_id;
	else if (job.sample_id != 0)
		spec.sample_id = job.sample_id;
	else if (job.experiment_id != 0)
		spec.experiment_id = job.experiment_id;
	for (unsigned int i = 0; i < (int)ns_experiment_storyboard_spec::ns_number_of_flavors; i++){
		spec.set_flavor((ns_experiment_storyboard_spec::ns_storyboard_flavor)i);
		specs.push_back(spec);
	}
}

//Counts the storyboard annotations on each plate in an experiment and stores them in sample_region_image_info.
//Then adds up, for the experiment, the plates that are excluded and not excluded from analysis (empty slots are not counted as plates)
//and how many of the non-excluded plates have at least one storyboard annotation, and stores these in the experiments table.
void ns_calculate_experiment_by_hand_annotation_completion(const ns_64_bit experiment_id, ns_image_server & image_server, ns_sql & sql) {
	sql << "SELECT name FROM experiments WHERE id = " << experiment_id;
	ns_sql_result experiment;
	sql.get_rows(experiment);
	if (experiment.size() == 0)
		throw ns_ex("ns_calculate_experiment_by_hand_annotation_completion()::Could not find experiment ") << experiment_id << " in the database";
	image_server.register_server_event(ns_image_server_event("Calculating by hand annotation completion for experiment ") << experiment[0][0] << "(" << experiment_id << ")", &sql);

	sql << "SELECT r.id, r.excluded_from_analysis, r.censored, r.reason_censored, "
		"s.excluded_from_analysis, s.censored, s.reason_censored "
		"FROM sample_region_image_info as r, capture_samples as s "
		"WHERE r.sample_id = s.id AND s.experiment_id = " << experiment_id << " ORDER BY s.name, r.name";
	ns_sql_result regions;
	sql.get_rows(regions);

	unsigned long number_of_plates(0), number_of_annotated_plates(0), number_of_excluded_plates(0);
	for (unsigned int i = 0; i < regions.size(); i++) {
		if (regions.size() > 0)
			image_server.add_subtext_to_current_event(ns_to_string((100 * i) / regions.size()) + "%...", &sql);

		//count this plate's storyboard annotations
		unsigned long number_of_annotations(0);
		ns_image_server_results_subject results_subject;
		results_subject.region_id = ns_atoi64(regions[i][0].c_str());
		ns_acquire_for_scope<ns_istream> in(image_server.results_storage.hand_curated_death_times(results_subject, sql).input());
		if (!in.is_null()) {
			try {
				ns_death_time_annotation_set set;
				set.read(ns_death_time_annotation_set::ns_censoring_and_movement_transitions, in()());
				for (unsigned int j = 0; j < set.size(); j++) {
					//ns_hand_annotation_loader treats mislabeled machine annotations in this file as storyboard annotations, so we do too.
					if (set[j].annotation_source == ns_death_time_annotation::ns_storyboard ||
						set[j].annotation_source == ns_death_time_annotation::ns_lifespan_machine)
						number_of_annotations++;
				}
			}
			catch (ns_ex& ex) {
				image_server.register_server_event(ns_image_server_event("Could not read by hand annotations for region ") << regions[i][0] << ": " << ex.text(), &sql);
			}
		}
		in.release();
		sql << "UPDATE sample_region_image_info SET by_hand_annotation_count=" << number_of_annotations
			<< ", by_hand_annotation_calculation_time=" << ns_current_time() << " WHERE id = " << regions[i][0];
		sql.send_query();

		//add the plate to the experiment totals
		const bool excluded = regions[i][1] != "0" || regions[i][4] != "0";
		//empty slots are censored with the reason "empty"; they hold no animals and so are not counted as plates
		const bool empty_slot = (regions[i][2] != "0" && regions[i][3] == "empty") || (regions[i][5] != "0" && regions[i][6] == "empty");
		if (empty_slot)
			continue;
		if (excluded) {
			number_of_excluded_plates++;
			continue;
		}
		number_of_plates++;
		if (number_of_annotations > 0)
			number_of_annotated_plates++;
	}

	sql << "UPDATE experiments SET "
		"number_of_plates_not_excluded=" << number_of_plates << ","
		"number_of_plates_excluded=" << number_of_excluded_plates << ","
		"number_of_plates_with_by_hand_annotations=" << number_of_annotated_plates << ","
		"by_hand_annotation_completion_calculation_time=" << ns_current_time() <<
		" WHERE id = " << experiment_id;
	sql.send_query();
}
#endif

void ns_processing_job_maintenance_processor::flag_job_as_being_processed(ns_sql & sql){
	if (parent_job.id != 0){
		sql << "UPDATE processing_jobs SET currently_under_processing=" << image_server->host_id() << " WHERE id=" << parent_job.id;
		sql.send_query();
	}
	ns_processing_job_processor::flag_job_as_being_processed(sql);
}



ns_64_bit ns_processing_job_maintenance_processor::run_job(ns_sql & sql) {
	try {
		delete_job_ = true;

		//	ns_movement_database_maintainer m;

		ns_image_server_event event("Performing task '");
		event << ns_maintenance_task_to_string(job.maintenance_task);
		if (job.maintenance_task != ns_maintenance_delete_files_from_disk_action) {
			event << "' on "
				<< job.experiment_name << "(" << job.experiment_id << ")" << job.sample_name << "(" << job.sample_id << ")"
				<< job.region_name << "(" << job.region_id << ")";
		}


		image_server->register_server_event(event, &sql);
		//just so the web-based UI shows that the job is being processed.  Not needed for locking.
		sql << "UPDATE processing_jobs SET currently_under_processing=" << image_server->host_id() << " WHERE id=" << job.id;
		sql.send_query();
		switch (job.maintenance_task) {
		#ifndef NS_ONLY_IMAGE_ACQUISITION
		case ns_maintenance_generate_sample_regions_from_mask: {
			if (job.sample_id == 0)
				throw ns_ex("No sample specified for region generation from mask");
			sql << "SELECT image_resolution_dpi FROM capture_samples WHERE id = " << job.sample_id;
			ns_sql_result res;
			sql.get_rows(res);
			if (res.size() == 0)
				throw ns_ex("Could not find sample ") << job.sample_id << " in db.";

			ns_image_processing_pipeline::generate_sample_regions_from_mask(job.sample_id, atof(res[0][0].c_str()), sql);
			break;
		}

		case ns_maintenance_recalc_worm_morphology_statistics: {
			if (job.region_id == 0)
				throw ns_ex("Can only calculate worm morphology timeseries for each region individually");
			ns_image_server_results_subject sub;
			sub.region_id = job.region_id;
			ns_image_server_results_file f(image_server->results_storage.worm_morphology_timeseries(sub, sql, false));
			ns_acquire_for_scope<ns_ostream> o(f.output());
			const std::string skip_recalc_string = image_server->get_cluster_constant_value("skip_image_loading_during_morphology_stat_recalc", "false", &sql);
			const bool recalc = skip_recalc_string != "true" &&  skip_recalc_string != "yes"  &&  skip_recalc_string != "1";
			ns_refine_image_statistics(job.region_id, recalc,o()(), sql);
			o.release();
		}
		case ns_maintenance_delete_movement_data:{
			std::vector<ns_64_bit> regions;
			if (job.region_id != 0) {
				regions.push_back(job.region_id);
			}
			else if (job.sample_id != 0) {
				sql << "SELECT r.id FROM sample_region_image_info as r WHERE r.sample_id = " << job.sample_id;
				ns_sql_result res;
				sql.get_rows(res);
				for (unsigned int i = 0; i < res.size(); i++) {
					ns_64_bit r_id = ns_atoi64(res[i][0].c_str());
					if (r_id != 0)
						regions.push_back(r_id);
				}
			}
			else if (job.experiment_id != 0) {
				sql << "SELECT r.id FROM sample_region_image_info as r, capture_samples as s WHERE r.sample_id = s.id AND s.experiment_id = " << job.experiment_id;
				ns_sql_result res;
				sql.get_rows(res);
				for (unsigned int i = 0; i < res.size(); i++) {
					ns_64_bit r_id = ns_atoi64(res[i][0].c_str());
					if (r_id != 0)
						regions.push_back(r_id);
				}
			}
			if (regions.empty())
				throw ns_ex("No region, sample, or experiment specified");
			for (unsigned int i = 0; i < regions.size(); i++) {
				const ns_64_bit region_id = regions[i];
				try {
					ns_delete_movement_analysis(region_id, true, sql);
				}
				catch (ns_ex & ex) {
					image_server_const.register_server_event(ex, &sql);
				}
			}
			break;
		}
		case ns_maintenance_recalc_image_stats: {

			ns_image_server_results_subject sub;
			if (job.region_id != 0) {
				sub.region_id = job.region_id;
				ns_region_metadata metadata;
				metadata.load_from_db(job.region_id, "", sql);
				ns_capture_sample_region_data data;
				//this will recalculate image statistics for all timepoints and save them to db.
				data.load_from_db(job.region_id, metadata, false, false, sql, true);

				//ns_image_server_results_file f(image_server->results_storage.capture_region_image_statistics(sub,sql,false));
				//ns_acquire_for_scope<ostream> o(f.output());
				//ns_capture_sample_region_data::output_region_data_in_jmp_format_header("",o());
				//data.output_region_data_in_jmp_format(o());
				//o.release();
			}
			else {
				//whole experiment
				ns_image_server_results_subject sub;
				sub.experiment_id = job.experiment_id;
				ns_image_server_results_file f(image_server->results_storage.capture_region_image_statistics(sub, sql, false));

				ns_capture_sample_region_statistics_set set;
				set.load_whole_experiment(job.experiment_id, sql, true);

				ns_acquire_for_scope<ns_ostream> o(f.output());
				ns_capture_sample_region_data::output_region_data_in_jmp_format_header("", o()());

				for (unsigned int j = 0; j < set.regions.size(); j++)
					set.regions[j].output_region_data_in_jmp_format(o()());

				o.release();

			}

			break;
		}
		case ns_maintenance_rerun_image_registration: {
			if (job.region_id == 0)
				throw ns_ex("No region specified for re-registration");
			ns_rerun_image_registration(job.region_id, sql);
			break;
		}

		case ns_maintenance_rebuild_movement_data:
		case ns_maintenance_rebuild_movement_from_stored_images:
		case ns_maintenance_rebuild_movement_from_stored_image_quantification:
		case ns_maintenance_rebuild_movement_data_from_stored_solution:
		case ns_maintenance_recalculate_censoring:
			analyze_worm_movement_across_frames(job, image_server, sql, true);
			break;
		case ns_maintenance_generate_movement_posture_visualization: {
			ns_high_precision_timer tm;
			tm.start();
			ns_time_path_solution solution;
			image_server_const.add_subtext_to_current_event("Loading data from disk...", &sql);
			solution.load_from_db(job.region_id, sql, true);

			ns_time_path_image_movement_analysis_memory_pool<ns_overallocation_resizer> memory_pool;
			ns_time_path_image_movement_analyzer<ns_overallocation_resizer> analyzer(memory_pool);
			const ns_time_series_denoising_parameters time_series_denoising_parameters(ns_time_series_denoising_parameters::load_from_db(job.region_id,sql));

			/*ns_image_server::ns_posture_analysis_model_cache::const_handle_t posture_analysis_model_handle;
			image_server->get_posture_analysis_model_for_region(job.region_id, posture_analysis_model_handle, sql);

			ns_acquire_for_scope<ns_analyzed_image_time_path_death_time_estimator> death_time_estimator(
				ns_get_death_time_estimator_from_posture_analysis_model(posture_analysis_model_handle().model_specification));*/
			analyzer.load_completed_analysis(job.region_id, solution, sql);
			//death_time_estimator.release();
			ns_region_metadata metadata;
			ns_hand_annotation_loader by_hand_region_annotations;
			metadata = by_hand_region_annotations.load_region_annotations(ns_death_time_annotation_set::ns_censoring_and_movement_transitions, job.region_id, sql);
			analyzer.add_by_hand_annotations(by_hand_region_annotations.annotations);
			image_server_const.add_subtext_to_current_event("\nGenerating visualization...", &sql);
			analyzer.generate_movement_posture_visualizations(false, job.region_id, solution,true, sql);
			image_server->register_job_duration(ns_process_movement_plate_and_individual_visualization, tm.stop());
			break;
		}
		case ns_maintenance_plate_and_individual_visualization: {
			throw ns_ex("Depreciated"); //automatically generated when movement_posture_visulization is generated
			/*ns_high_precision_timer tm;
			tm.start();
			ns_time_path_solution solution;
			solution.load_from_db(job.region_id, sql, true);
			const ns_time_series_denoising_parameters time_series_denoising_parameters(ns_time_series_denoising_parameters::load_from_db(job.region_id, sql));

			ns_image_server::ns_posture_analysis_model_cache::const_handle_t posture_analysis_model_handle;
			image_server->get_posture_analysis_model_for_region(job.region_id, posture_analysis_model_handle, sql);

			ns_time_path_image_movement_analyzer analyzer;
			ns_acquire_for_scope<ns_analyzed_image_time_path_death_time_estimator> death_time_estimator(
				ns_get_death_time_estimator_from_posture_analysis_model(posture_analysis_model_handle().model_specification));
			analyzer.load_completed_analysis(job.region_id, solution, time_series_denoising_parameters, &death_time_estimator(), sql);
			death_time_estimator.release();
			analyzer.generate_death_aligned_movement_posture_visualizations(false, job.region_id, ns_movement_cessation, solution, sql);
			image_server->register_job_duration(ns_process_movement_posture_aligned_visualization, tm.stop());
			break;*/
		}


		case ns_maintenance_rebuild_sample_time_table: {

			throw ns_ex("Depreciated!");
			/*
			if (job.region_id != 0)
				throw ns_ex("ns_processing_job_scheduler::Cannot rebuild sample image table for just a single region!");
			if (job.sample_id != 0)
				m.build_sample_time_relationship_table_from_captured_images(job.sample_id, 0, sql);
			else if (job.experiment_id != 0)
				m.rebuild_sample_time_relationship_table(sql, job.experiment_id);
			else
				m.rebuild_sample_time_relationship_table(sql);
			break;*/
		}
		case ns_maintenance_check_for_file_errors: {
			ns_check_for_file_errors(job, sql);
			break;
		}
		case ns_maintenance_determine_disk_usage: {
			if (job.experiment_id == 0 || job.sample_id != 0)
				throw ns_ex("ns_processing_job_scheduler::run_job_from_push_queue()::Disk Usage stats can only be calculated on entire experiments");
			image_server->calculate_experiment_disk_usage(job.experiment_id, sql);
			break;
		}
		case ns_maintenance_determine_by_hand_annotation_completion: {
			if (job.experiment_id == 0 || job.sample_id != 0)
				throw ns_ex("ns_processing_job_scheduler::run_job_from_push_queue()::By hand annotation completion can only be calculated on entire experiments");
			ns_calculate_experiment_by_hand_annotation_completion(job.experiment_id, *image_server, sql);
			break;
		}
		case ns_maintenance_compress_stored_images: {
			std::vector<std::string> image_columns_to_convert;
			image_columns_to_convert.push_back("image_id");
			image_columns_to_convert.push_back(ns_processing_step_db_column_name(ns_process_spatial));
			image_columns_to_convert.push_back(ns_processing_step_db_column_name(ns_process_worm_detection));
			const unsigned long number_of_images_to_run_per_batch(10);
			//translate experiment-wide or sample-wide jobs into a bunch of region jobs
			vector<ns_64_bit> region_ids_to_spawn;
			if (job.image_id == 0) {
				if (job.region_id == 0 && job.sample_id == 0) {
					if (job.experiment_id == 0)
						throw ns_ex("No experiment id specified for jpb");
					sql << "SELECT r.id FROM sample_region_image_info as r, capture_samples as s WHERE r.sample_id = s.id AND s.experiment_id = "
						<< job.experiment_id;
					ns_sql_result res;
					sql.get_rows(res);
					for (unsigned int i = 0; i < res.size(); i++) {
						region_ids_to_spawn.push_back(ns_atoi64(res[i][0].c_str()));
					}
				}
				else if (job.region_id == 0) {
					if (job.experiment_id == 0)
						throw ns_ex("No experiment id specified for jpb");
					sql << "SELECT r.id FROM sample_region_image_info as r WHERE r.sample_id = " << job.sample_id;
					ns_sql_result res;
					sql.get_rows(res);
					for (unsigned int i = 0; i < res.size(); i++) {
						region_ids_to_spawn.push_back(ns_atoi64(res[i][0].c_str()));
					}
				}
				else region_ids_to_spawn.push_back(job.region_id);
				if (region_ids_to_spawn.size() > 0) {
					image_server->register_server_event(ns_image_server_event("Spawning new jobs for ") << region_ids_to_spawn.size() << " region(s)", &sql);

					ns_processing_job new_job(job);
					new_job.maintenance_task = ns_maintenance_compress_stored_images;

					for (unsigned int i = 0; i < region_ids_to_spawn.size(); i++) {
						sql << "SELECT id FROM sample_region_images WHERE region_info_id = " << region_ids_to_spawn[i];
						ns_sql_result region_images;
						sql.get_rows(region_images);

						new_job.region_id = region_ids_to_spawn[i];
						for (unsigned int j = 0; j < image_columns_to_convert.size(); j++) {
							for (unsigned int k = 0; k < region_images.size(); k += number_of_images_to_run_per_batch) {
								new_job.id = 0;
								new_job.subregion_position.x = k;
								new_job.image_id = j + 1;
								new_job.save_to_db(sql);
							}
						}
					}
					ns_image_server_push_job_scheduler::request_job_queue_discovery(sql);
					break;
				}
				else image_server->register_server_event(ns_image_server_event("No subject images produced!"), &sql);
				break;
			}
			else {
				ns_64_bit column_to_process = job.image_id - 1;
				if (column_to_process >= image_columns_to_convert.size())
					throw ns_ex("Invalid image column specification");

				sql << "SELECT " << image_columns_to_convert[column_to_process] << " FROM sample_region_images WHERE region_info_id = " << job.region_id;
				ns_sql_result images;
				sql.get_rows(images);
				unsigned long start_i(job.subregion_position.x);
				unsigned long stop_i(start_i + number_of_images_to_run_per_batch);
				if (start_i > images.size())
					start_i = images.size();
				if (stop_i > images.size())
					stop_i = images.size();
				if (start_i == stop_i) {
					image_server->register_server_event(ns_image_server_event("No subject images produced!"), &sql);
					break;
				}

				cerr << "Compressing images " << start_i << "-" << stop_i << ":";
				ns_image_standard image;
				image.use_more_memory_to_avoid_reallocations(true);
				for (unsigned int i = start_i; i < stop_i; i++) {
					try {
						cerr << i - start_i << "...";
						ns_64_bit id(ns_atoi64(images[i][0].c_str()));
						if (id == 0)
							continue;
						ns_image_server_image im;
						im.load_from_db(id, &sql);
						ns_image_server_image old_im(im);
						ns_image_type image_type(ns_get_image_type(im.filename));
						if (image_type == ns_jp2k || image_type == ns_jpeg)
							continue;
						ns_image_storage_source_handle<ns_8_bit> im_source(image_server->image_storage.request_from_storage(im, &sql));
						im_source.input_stream().pump(image, 1024);
						bool b;
						ns_add_image_suffix(im.filename, ns_jp2k);

						string compression_rate = image_server->get_cluster_constant_value("jp2k_compression_rate", ns_to_string(NS_DEFAULT_JP2K_COMPRESSION), &sql);
						float compression_rate_f = atof(compression_rate.c_str());
						if (compression_rate_f <= 0)
							throw ns_ex("Invalid compression rate: ") << compression_rate_f;

						ns_image_storage_reciever_handle<ns_8_bit> im_dest(image_server->image_storage.request_storage(
							im, ns_jp2k, compression_rate_f, 2048, &sql, b, false, ns_image_storage_handler::ns_forbid_volatile));
						image.pump(im_dest.output_stream(), 2048);
						im.save_to_db(im.id, &sql);
						image_server->image_storage.delete_from_storage(old_im, ns_delete_long_term, &sql);
					}
					catch (ns_ex & ex) {
						image_server->register_server_event(ex, &sql);
					}
				}
			}
			break;
		}
		case ns_maintenance_rebuild_worm_movement_table: {

			throw ns_ex("Depreciated!");
			/*
			if (job.region_id != 0)
				m.build_worm_movement_table_from_sample_time_relationships(job.sample_id, sql, job.region_id, 0, 0);
			else if (job.sample_id != 0)
				m.build_worm_movement_table_from_sample_time_relationships(job.sample_id, sql, 0,0,0);
			else if (job.experiment_id != 0)
				m.build_worm_movement_table_from_experiment_sample_time_relationships(job.experiment_id, sql);
			else m.build_worm_movement_table_from_experiment_sample_time_relationships(sql);
			break;
			*/
		}
		case ns_maintenance_generate_animal_storyboard: {
			ns_experiment_storyboard s;
			std::vector<ns_experiment_storyboard_spec> specs;
			ns_storyboard_spec_from_job(job, specs);
			const unsigned long neighbor_distance_to_juxtipose(atol(image_server->get_cluster_constant_value("storyboard_neighbor_distance_to_juxtipose_in_pixels", "50", &sql).c_str()));
			vector<char> storyboard_has_valid_worms(specs.size(), 0);

			bool empty_storyboard(false);
			std::vector<ns_ex> generation_errors(specs.size());
			ns_experiment_storyboard_compiled_event_set compiled_event_set;
			for (unsigned int j = 0; j < specs.size(); j++) {
				try {
					specs[j].minimum_distance_to_juxtipose_neighbors = neighbor_distance_to_juxtipose;
					if (specs.size() > 1)
						image_server_const.add_subtext_to_current_event("Compiling storyboard " + ns_to_string(j + 1) + " of " + ns_to_string(specs.size()) + "\n", &sql);

					if (compiled_event_set.need_to_reload_for_new_spec(specs[j]))
						compiled_event_set.load(specs[j], sql);
					else image_server_const.add_subtext_to_current_event("Running fast using cached annotations.\n", &sql);


					if (!s.create_storyboard_metadata_from_machine_annotations(specs[j], compiled_event_set, sql)) {
						empty_storyboard = true;
						continue;
					}
					else
						storyboard_has_valid_worms[j] = true;


					ns_experiment_storyboard_manager man;
					man.delete_metadata_from_db(specs[j], sql);
					man.save_metadata_to_db(specs[j], s, ns_xml, sql);

					image_server_const.add_subtext_to_current_event("Validating stored metadata\n", &sql);
					s.check_that_all_time_path_information_is_valid(sql);
					//reload the storyboard just to confirm it still works
					if (1) {
						ns_experiment_storyboard s2;
						try {
							ns_experiment_storyboard_manager man2;
							man2.load_metadata_from_db(specs[j], s2, sql);
						}
						catch (ns_ex & ex) {
							ex << "\n" << s.compare(s2).text();
							throw ex;
						}
						ns_ex ex(s.compare(s2).text());
						if (ex.text().size() > 0)
							throw ex;
					}
				}
				catch (ns_ex & ex) {
					image_server_const.add_subtext_to_current_event(ex.text(), &sql);
					generation_errors[j] = ex;
				}
			}

			if (empty_storyboard) {
				for (unsigned int j = 0; j < specs.size(); j++) {
					if (storyboard_has_valid_worms[j]) {
						ns_experiment_storyboard_manager man;
						man.delete_metadata_from_db(specs[j], sql);
					}
				}
				throw ns_ex("The storyboard could not be generated as no dead or potentially dead worms were identified");
			}
			bool there_were_errors(false);
			//if this is a job for a specific region or sample, just do the work
			if (job.region_id != 0 || job.sample_id != 0) {
				for (unsigned int j = 0; j < specs.size(); j++) {
					if (compiled_event_set.need_to_reload_for_new_spec(specs[j]))
						compiled_event_set.load(specs[j], sql);
					else image_server_const.add_subtext_to_current_event("Running fast using cached annotations.\n", &sql);

					if (!generation_errors[j].text().empty()) {
						there_were_errors = true;
						continue;
					}
					if (specs.size() > 1)
						image_server_const.add_subtext_to_current_event("Rendering storyboard " + ns_to_string(j + 1) + " of " + ns_to_string(specs.size()) + "\n", &sql);
					if (!s.create_storyboard_metadata_from_machine_annotations(specs[j], compiled_event_set, sql))
						break;
					ns_experiment_storyboard_manager man;
					man.load_metadata_from_db(specs[j], s, sql);
					s.prepare_to_draw(sql);
					ns_image_standard ima;
					for (unsigned int i = 0; i < man.number_of_sub_images(); i++) {
						try {
							s.draw(i, ima, true, sql);
							man.save_image_to_db(i, specs[j], ima, sql);
						}
						catch (ns_ex & ex) {
							generation_errors.push_back(ex);
						}
					}
				}
			}
			//if this is an experiment job, divvy up the tasks among the cluster
			else {
				for (unsigned int j = 0; j < specs.size(); j++) {
					if (!generation_errors[j].text().empty()) {
						there_were_errors = true;
						break;
					}
				}
				if (!there_were_errors) {
					ns_experiment_storyboard_manager man;
					man.load_metadata_from_db(specs[0], s, sql);
					ns_processing_job j(job);
					j.maintenance_task = ns_maintenance_generate_animal_storyboard_subimage;
					for (unsigned int i = 0; i < man.number_of_sub_images(); i += 5) {
						j.id = 0;
						j.image_id = i;
						try {
							j.save_to_db(sql);
						}
						catch (ns_ex & ex) {
							generation_errors.push_back(ex);
						}
					}
					//update db stats
					sql << "UPDATE experiments SET "
						<< "latest_storyboard_build_timestamp = UNIX_TIMESTAMP(NOW()),"
						<< "last_timepoint_in_latest_storyboard_build = " << s.last_timepoint_in_storyboard << ","
						<< "number_of_regions_in_latest_storyboard_build = " << s.number_of_regions_in_storyboard
						<< " WHERE id = " << job.experiment_id;
					sql.send_query();
					ns_image_server_push_job_scheduler::request_job_queue_discovery(sql);
				}
			}
			if (generation_errors.size() > 0) {
				if (there_were_errors) {
					ns_ex ex("One or more errors were encountered while generating storyboards.");
					for (unsigned long i = 0; i < generation_errors.size(); i++)
						ex << "\n" << generation_errors[i].text();
					throw ex;
				}
			}
			else {
				if (there_were_errors)
					throw ns_ex("One or more errors were encountered while generating storyboards.");
			}

			break;
		}
		case ns_maintenance_generate_animal_storyboard_subimage: {
			std::vector<ns_experiment_storyboard_spec> specs;
			ns_storyboard_spec_from_job(job, specs);
			const ns_64_bit start(job.image_id),
				stop(job.image_id + 5);
			for (unsigned int j = 0; j < specs.size(); j++) {
				ns_image_server::ns_storyboard_cache::const_handle_t storyboard;
				image_server->get_storyboard(specs[j], storyboard, sql);
				image_server->register_server_event(ns_image_server_event("Rendering a type ") << (j + 1) << " storyboard, divisions " << start + 1 << "-" << stop + 1 << " of " << storyboard().storyboard.divisions.size() << " (job " << job.id << ")", &sql);
				ns_image_standard ima;
				for (ns_64_bit i = start; i < stop && i < storyboard().manager.number_of_sub_images(); i++) {
					image_server->add_subtext_to_current_event(std::string("\nRendering division ") + ns_to_string(i) + "\n", &sql);
					storyboard().storyboard.draw((unsigned long)i, ima, true, sql);
					storyboard().manager.save_image_to_db_no_error_handling((unsigned long)i, specs[j], ima, sql);
				}
			}
			break;
		}
#endif
		case ns_maintenance_delete_files_from_disk_request:
			delete_job_ = false;
			ns_handle_file_delete_request(job, sql);
			break;
		case ns_maintenance_delete_files_from_disk_action:
			parent_job = ns_handle_file_delete_action(job, sql);
			break;
		case ns_maintenance_delete_images_from_database:
			ns_handle_image_metadata_delete_action(job, sql);
			break;
	#ifndef NS_ONLY_IMAGE_ACQUISITION
		case ns_maintenance_generate_subregion_mask: {

			ns_image_server_captured_image_region region_image;
			region_image.region_info_id = job.region_id;
			sql << "SELECT e.id, r.name, e.name,s.name,s.device_name,s.id FROM experiments as e, capture_samples as s, sample_region_image_info as r "
				"WHERE e.id = s.experiment_id AND s.id = r.sample_id AND r.id = " << job.region_id;
			ns_sql_result res;
			sql.get_rows(res);
			if (res.empty())
				throw ns_ex("Could not find region in db:") << job.region_id;
			region_image.experiment_id = ns_atoi64(res[0][0].c_str());
			region_image.region_name = res[0][1];
			region_image.experiment_name = res[0][2];
			region_image.sample_name = res[0][3];
			region_image.device_name = res[0][4];
			region_image.sample_id = ns_atoi64(res[0][5].c_str());
			region_image.region_images_id = 1;
			region_image.captured_images_id = 1;
			region_image.capture_time = 1;
			region_image.capture_images_image_id = 1;
			//		cout << region_image.filename(&sql);


			ns_worm_multi_frame_interpolation mfi;

			ns_image_standard heat_map, static_mask;

			bool had_to_use_local_storage;

			//calculate heat map
			sql << "SELECT number_of_frames_used_to_mask_stationary_objects FROM sample_region_image_info WHERE id = " << region_image.region_info_id;
			//ns_sql_result res;
			sql.get_rows(res);
			if (res.size() == 0)
				throw ns_ex("ns_image_processing_pipeline::calculate_static_mask_and_heat_map::Could not load region information for region ") << region_image.region_info_id;
			const unsigned long number_of_frames_used_to_mask_stationary_objects(atol(res[0][0].c_str()));

			mfi.load_all_region_worms(region_image.region_info_id, sql, false);
			mfi.generate_heat_map(heat_map, number_of_frames_used_to_mask_stationary_objects, sql);
			//save the heat map to disk
			ns_image_server_image a_vis = region_image.create_storage_for_processed_image(ns_process_heat_map, ns_tiff, &sql);
			ns_image_storage_reciever_handle<ns_8_bit> a_vis_o = image_server->image_storage.request_storage(
				a_vis,
				ns_tiff, 1.0, 1024, &sql, had_to_use_local_storage, false, ns_image_storage_handler::ns_forbid_volatile);
			heat_map.pump(a_vis_o.output_stream(), 1024);
			a_vis.mark_as_finished_processing(&sql);



			ns_worm_multi_frame_interpolation::generate_static_mask_from_heatmap(heat_map, static_mask);

			//save the static mask to disk
			ns_image_server_image b_vis = region_image.create_storage_for_processed_image(ns_process_static_mask, ns_tiff, &sql);
			ns_image_storage_reciever_handle<ns_8_bit> b_vis_o = image_server->image_storage.request_storage(
				b_vis,
				ns_tiff, 1.0, 1024, &sql, had_to_use_local_storage, false, ns_image_storage_handler::ns_forbid_volatile);
			static_mask.pump(b_vis_o.output_stream(), 1024);
			b_vis.mark_as_finished_processing(&sql);

			sql << "UPDATE sample_region_images SET currently_under_processing=0 WHERE region_info_id = " << region_image.region_info_id;
			sql.send_query();
			//sql << "UPDATE worm_movement SET problem=0,calculated=0 WHERE region_info_id = " << region_image.region_info_id;
			//sql.send_query();
			sql.send_query("COMMIT");

			break;
		}
		#endif
		default: throw ns_ex("ns_processing_job_scheduler::Unknown maintenance task");
		}
	}
	catch (ns_ex & ex) {
		ns_64_bit id = image_server_const.register_server_event(ex, &sql);
		return id;
	}
	return 0;
}
#ifndef NS_ONLY_IMAGE_ACQUISITION
ns_64_bit ns_processing_job_image_processor::run_job(ns_sql & sql){
	try {
		if (job.mask_id == 0)
			throw ns_ex("ns_processing_job_scheduler::run_job_from_push_queue()::Operation not implemented.");
		ns_image_server_image source_image;
		source_image.id = job.image_id;
		const float image_resolution(pipeline->process_mask(source_image, job.mask_id, sql));

		//if the mask is assigned to a capture sample, use it to generate regions for that sample.
		sql << "SELECT id FROM capture_samples WHERE mask_id = " << job.mask_id;
		ns_sql_result res;
		sql.get_rows(res);
		if (res.size() == 0)
			throw ns_ex("Analyze mask step yielded no masks!");
		if (res.size() > 0) {
			vector<ns_ex> exceptions;
			for (std::vector<ns_ex>::size_type i = 0; i < res.size(); i++) {
				try {
					pipeline->generate_sample_regions_from_mask(ns_atoi64(res[i][0].c_str()), image_resolution, sql);
				}
				catch (ns_ex & ex) {
					exceptions.push_back(ex);
				}
			}
			if (!exceptions.empty()) {
				ns_64_bit id;
				for (std::vector<ns_ex>::size_type i = 0; i < exceptions.size(); i++) {
					id = image_server->register_server_event(exceptions[i], &sql);
				}
				return id;
			}
		}
	}
	catch (ns_ex & ex) {
		image_server_const.register_server_event(ns_ex("Error processing mask: ") << ex.text(),&sql);
	}
	return 0;
}
#endif
